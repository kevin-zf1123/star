#include "retas/selection_trace.hpp"
#include <bit>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
int checks{};
void check(bool value, const char* text) {
    ++checks;
    if (!value)
        throw std::runtime_error(text);
}
template <class F> void rejects(F action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "hostile active configuration is rejected");
}
}  // namespace
int main() {
    try {
        using namespace retas;
        SelectTraceSettings settings;
        check(settings == SelectTraceSettings{} && settings.create_type == 0 && settings.move_image == 0 &&
                  settings.validation_mode == 0 && settings.expand_on == 0 && settings.expand_mm == 0.2 &&
                  settings.expand_px == 2 && settings.width_mm == 3 && settings.width_px == 30 &&
                  !settings.pressure_on && !settings.sync_view_scale && settings.pattern_raw == 1,
              "typed settings retain shared and Trace-local defaults");
        const auto basic = configure_trace_stroke(settings, 144, false);
        check(basic.radius16 == 240 && basic.radius_pixels == 15 && basic.pattern == RasterStrokePattern::Circle &&
                  basic.operation_mode == 2 && basic.hardness == 100 && basic.interval == 15 &&
                  basic.spacing_factor == 0.15,
              "default trace creates the native30px fixed mode2 packet");
        check(!basic.sampling_enabled && basic.sampling_level == 0 && basic.target_flags == 0 && !basic.mask_enabled &&
                  !basic.circle_antialias && !basic.subpixel_coordinates && !basic.stationary_repeat &&
                  !basic.fade_step && !basic.pressure_on_opacity && basic.terminal == RasterStrokeTerminal::Base,
              "trace packet disables unsupported color/AA/sampling machinery");
        settings.width_px = 7;
        check(std::bit_cast<std::uint32_t>(configure_trace_stroke(settings, 144, false).radius16) == 0x42600000u,
              "7px produces float radius16=56");
        settings.sync_view_scale = true;
        check(std::bit_cast<std::uint32_t>(configure_trace_stroke(settings, 144, false, 6144).radius16) == 0x42155555u,
              "7px at150percent zoom preserves nativefloat synchronization rounding");
        check(std::bit_cast<std::uint32_t>(configure_trace_stroke(settings, 144, true, 6144).radius16) == 0x42b56ad5u,
              "3mm144DPI sync golden preserves firstfloat store before scaling");
        settings.sync_view_scale = false;
        check(std::bit_cast<std::uint32_t>(configure_trace_stroke(settings, 144, true).radius16) == 0x43081020u,
              "3mm144DPI uses the pinned reciprocal and float store");
        check(configure_trace_stroke(settings, 288, true).radius16 ==
                  2 * configure_trace_stroke(settings, 144, true).radius16,
              "metric width tracks selection-owner DPI");
        settings.width_px = 1;
        check(configure_trace_stroke(settings, 144, false).radius_pixels == 0.5,
              "minimum positive pixel width remains a half-pixel radius");
        for (bool pressure : {false, true}) {
            settings.pressure_on = pressure;
            const auto packet = configure_trace_stroke(settings, 144, false);
            check(packet.pressure_on == pressure && !packet.pressure_on_opacity &&
                      packet.pressure_off_copy_mode != pressure,
                  "Trace enables width pressure alone and preserves pressure-off flag");
        }
        for (int raw : {0, 1, 2, -1, std::numeric_limits<int>::max()}) {
            settings.pattern_raw = raw;
            const auto packet = configure_trace_stroke(settings, 144, false);
            check(packet.pattern_raw == raw &&
                      packet.pattern == (raw == 1 ? RasterStrokePattern::Circle : RasterStrokePattern::Square),
                  "only Pattern1 selects circle without corrupting stored raw value");
        }
        settings.create_type = -3;
        settings.move_image = 99;
        settings.validation_mode = 7;
        settings.expand_on = 1;
        settings.expand_mm = std::numeric_limits<double>::quiet_NaN();
        settings.expand_px = -2;
        check(configure_trace_stroke(settings, 144, false).radius16 == 8,
              "shared selection and Expand residue are stored but do not expand or gate the stroke packet");
        settings.width_mm = std::numeric_limits<double>::quiet_NaN();
        check(configure_trace_stroke(settings, std::numeric_limits<double>::quiet_NaN(), false, 0).radius16 == 8,
              "inactive metric and view-sync channels are not evaluated");
        settings.width_mm = 3;
        settings.width_px = 0;
        check(std::bit_cast<std::uint32_t>(configure_trace_stroke(settings, 144, true).radius16) == 0x43081020u,
              "metric mode ignores invalid inactive pixel field");
        for (int width : {0, -1, std::numeric_limits<int>::max()}) {
            settings.width_px = width;
            rejects([&] { configure_trace_stroke(settings, 144, false); });
        }
        for (double width : {0.0, -1.0, std::numeric_limits<double>::infinity(),
                             std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::denorm_min()}) {
            settings.width_mm = width;
            rejects([&] { configure_trace_stroke(settings, 144, true); });
        }
        settings.width_mm = 3;
        for (double dpi : {0.0, -1.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::max()})
            rejects([&] { configure_trace_stroke(settings, dpi, true); });
        settings.width_px = 7;
        settings.sync_view_scale = true;
        for (int zoom : {0, -1})
            rejects([&] { configure_trace_stroke(settings, 144, false, zoom); });
        settings.expand_mm = 0.2;
        const auto snapshot = settings;
        (void)configure_trace_stroke(settings, 144, false, 8192);
        check(settings == snapshot, "configuration leaves provider values unchanged");
        std::cout << checks << " selection trace configuration checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
