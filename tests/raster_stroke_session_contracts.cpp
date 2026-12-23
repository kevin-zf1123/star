#include "retas/raster_stroke_session.hpp"
#include "retas/fill.hpp"
#include "retas/eraser_stroke.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <new>
#include <stdexcept>

namespace {
int checks{};
long fail_after = -1;
void check(bool result, const char* message) {
    ++checks;
    if (!result)
        throw std::runtime_error(message);
}
retas::RasterStrokeRuntime runtime(int width = 2, int interval = 100) {
    retas::BrushToolSettings settings;
    settings.width_px = width;
    settings.interval = interval;
    settings.pattern_raw = 0;
    return retas::configure_raster_stroke(settings, retas::RasterStrokeTargetContext{});
}
constexpr retas::Pixel red{65535, 0, 0, 65535};
}  // namespace
void* operator new(std::size_t size) {
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (auto* result = std::malloc(size ? size : 1))
        return result;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete(void* value) noexcept {
    std::free(value);
}
void operator delete[](void* value) noexcept {
    std::free(value);
}
void operator delete(void* value, std::size_t) noexcept {
    std::free(value);
}
void operator delete[](void* value, std::size_t) noexcept {
    std::free(value);
}

int main() {
    try {
        using namespace retas;
        // Recompose the full mask against the press-time image at each
        // reversal. Revisiting a translucent pixel must not deepen its ink.
        for (bool sampled : {false, true}) {
            auto config = runtime(9, 20);
            config.operation_mode = sampled ? 1 : 2;
            config.sampling_enabled = sampled;
            config.sampling_level = 2;
            config.pressure_on = true;
            config.pattern = RasterStrokePattern::Circle;
            config.circle_antialias = true;
            config.terminal = RasterStrokeTerminal::Blend;
            config.writeback_mode_raw = 1;
            auto color = Pixel::rgba8(115, 217, 34, 186);
            Raster source(540, 95);
            for (int y = 12; y < 75; ++y)
                for (int x = 230; x < 289; ++x)
                    source.set_pixel(x, y, Pixel::rgba8(221, 33, 45, 131));
            RasterStrokeSession stroke(source, config, color);
            check(stroke.begin({18, 18}, .7).handled, "start a translucent stroke");
            int n = 0;
            for (auto at :
                 {Point{118, 40}, Point{242, 58}, Point{270, 62}, Point{455, 77}, Point{519, 44}, Point{314, 39},
                  Point{248, 49}, Point{218, 29}, Point{262, 34}, Point{284, 55}, Point{109, 71}}) {
                auto before = stroke.raster();
                auto result = stroke.append(at, .24 + .18 * (++n % 5));
                check(result.handled && !result.cancelled, "paint through reversal");
                const auto temporary = stroke.temporary_layers();
                const auto& mask = *temporary->raster->planes[0].raster;
                for (int y = 0; y < source.height; ++y)
                    for (int x = 0; x < source.width; ++x) {
                        auto expected = source.pixel(x, y);
                        const auto alpha = mask.pixel(x, y).a;
                        if (alpha) {
                            auto ink = color;
                            ink.a = std::uint16_t(std::uint64_t(ink.a) * alpha / 65535);
                            expected = raster_stroke_mix_pixel(expected, ink, 32, config.terminal, ink.a >> 8);
                        }
                        if (expected != stroke.raster().pixel(x, y))
                            throw std::runtime_error("coverage differs from a full paint over the original");
                        if (expected != before.pixel(x, y) && !result.dirty.contains(x, y))
                            throw std::runtime_error("packet omitted a changed or retracted pixel");
                    }
            }
            check(stroke.finish({75, 65}, 0.).handled && stroke.changed(), "finish a translucent stroke");
        }
        Raster original(32, 16);
        RasterStrokeSession session(original, runtime(), red);
        auto output = session.begin({2, 5});
        check(output.handled && !output.changed && session.active() && !session.changed() &&
                  session.raster().same_pixels(original),
              "begin seeds a captured stroke without producing pixels");
        output = session.append({11, 5});
        check(output.handled && output.changed && output.dabs_emitted == 5 &&
                  session.progress().cumulative_distance == 9 && session.progress().last_dab_distance == 8,
              "horizontal golden emits centers2,4,6,8,10 and retains actual spacing distance");
        output = session.finish({13, 5});
        check(output.handled && output.dabs_emitted == 1 && session.finished() &&
                  session.progress().dabs_emitted == 6 && session.progress().last_dab_distance == 10 &&
                  session.progress().cumulative_distance == 11,
              "release extends spacing state without forcing a final endpoint dab");
        check(session.raster().pixel(12, 5) == red && !session.raster().pixel(13, 5).a &&
                  original.same_pixels(session.source()),
              "actual pixel output and detached source reflect the golden centers");
        check(!session.append({14, 5}).handled && !session.begin({0, 0}).handled,
              "finished session cannot accept new live events or restart");
        RasterStrokeSession split(original, runtime(), red);
        split.begin({2, 5});
        split.append({3, 5});
        split.append({7, 5});
        split.append({11, 5});
        split.finish({13, 5});
        check(split.raster().same_pixels(session.raster()) &&
                  split.progress().dabs_emitted == session.progress().dabs_emitted &&
                  split.progress().last_dab_distance == session.progress().last_dab_distance,
              "collinear event splitting retains spacing and pixels rather than resetting each Canvas move");

        RasterStrokeSession diagonal(original, runtime(1, 200), red);
        diagonal.begin({1, 1});
        diagonal.append({5, 3});
        check(diagonal.progress().dabs_emitted == 3 && diagonal.raster().pixel(1, 1) == red &&
                  diagonal.raster().pixel(3, 2) == red && diagonal.raster().pixel(5, 3) == red &&
                  !diagonal.raster().pixel(2, 2).a && !diagonal.raster().pixel(4, 3).a,
              "Bresenham and rtDouble2Int golden accepts Euclidean-distance centers1,1/3,2/5,3");
        RasterStrokeSession reverse(original, runtime(1, 200), red);
        reverse.begin({5, 3});
        reverse.append({1, 1});
        check(reverse.progress().dabs_emitted == 3 && reverse.raster().pixel(5, 3) == red &&
                  reverse.raster().pixel(3, 2) == red && reverse.raster().pixel(1, 1) == red,
              "negative-major direction keeps the native walker ordering");

        auto pressed = runtime(4, 50);
        pressed.pressure_on = true;
        pressed.pressure_off_copy_mode = false;
        RasterStrokeSession pressure(original, pressed, red);
        pressure.begin({2, 8}, 1);
        pressure.append({6, 8}, 0);
        check(pressure.progress().dabs_emitted == 4 && pressure.progress().previous_strength == 0 &&
                  pressure.raster().pixel(6, 8) == red,
              "decreasing pressure interpolates across major steps and zero radius advances finitely");
        pressure.finish({8, 8}, 1);
        check(pressure.finished() && pressure.progress().previous_strength == 0,
              "release ignores the supplied pressure and retains the required zero taper sample");
        RasterStrokeSession duplicate(original, pressed, red);
        duplicate.begin({4, 4}, 0.75);
        auto before = duplicate.progress();
        output = duplicate.append({4, 4}, 0.1);
        check(output.handled && !output.changed && !output.dabs_emitted &&
                  duplicate.progress().previous_strength == before.previous_strength &&
                  duplicate.progress().input_samples == before.input_samples,
              "duplicate move coordinates do not replace accepted pressure or sequence state");
        output = duplicate.finish({4, 4}, 0.2);
        check(output.changed && output.dabs_emitted == 1 && duplicate.finished() &&
                  duplicate.progress().previous_strength == 0,
              "click release emits the initial-pressure dab and then records zero taper");

        auto mask = std::make_shared<BinaryMask>(32, 16);
        mask->set(4, 5);
        mask->set(8, 5);
        RegionSelection selected;
        selected.state = SelectionLayerState::Mask;
        selected.mask = mask;
        selected.bounds = {4, 5, 5, 1};
        auto selection = project_selection(selected, {0, 0}, 32, 16);
        RasterStrokeSession masked(original, runtime(), red, selection);
        masked.begin({2, 5});
        selection.reset();
        masked.append({11, 5});
        masked.finish({11, 5});
        check(masked.raster().pixel(4, 5) == red && masked.raster().pixel(8, 5) == red &&
                  !masked.raster().pixel(6, 5).a && masked.dirty() == Rect{4, 5, 5, 1},
              "captured nonrectangular selection gates final pixels despite later caller selection changes");
        auto changing = runtime();
        RasterStrokeSession captured(original, changing, red);
        changing.radius_pixels = 15;
        captured.begin({4, 4});
        captured.finish({4, 4});
        check(captured.runtime().radius_pixels == 1 && !captured.raster().pixel(6, 4).a,
              "session freezes runtime instead of rereading caller settings");

        auto canvas_before = split.raster();
        const auto previous = split.progress();
        split.cancel();
        check(split.raster().same_pixels(original) && !split.changed() && !split.active() && !split.finished() &&
                  split.dirty() == Rect{},
              "cancel exposes the original source with no allocation or document writeback");
        check(!canvas_before.same_pixels(split.raster()) && split.progress().dabs_emitted == previous.dabs_emitted,
              "cancellation discards visible stroke while retaining bounded diagnostics");
        RasterStrokeSession cancelled(original, runtime(), red);
        std::stop_source stop;
        stop.request_stop();
        check(cancelled.begin({1, 1}, 1, stop.get_token()).cancelled && !cancelled.active(),
              "cancelled begin does not publish stream state");
        cancelled.begin({1, 1});
        cancelled.append({8, 1});
        const auto preview = cancelled.raster();
        const auto state = cancelled.progress();
        output = cancelled.append({12, 1}, 1, stop.get_token());
        check(output.cancelled && !output.changed && cancelled.raster().same_pixels(preview) &&
                  cancelled.progress().input_samples == state.input_samples,
              "cancelled append keeps the previous successful preview and state");
        output = cancelled.append({double(INT32_MAX) + 1, 1});
        check(!output.handled && !output.error.empty() && cancelled.raster().same_pixels(preview) &&
                  cancelled.progress().input_samples == state.input_samples,
              "unrepresentable endpoint preserves the complete prior event");

        int failures = 0;
        bool complete = false;
        for (long allocation = 0; allocation < 128; ++allocation) {
            RasterStrokeSession trial(original, runtime(), red);
            trial.begin({2, 5});
            trial.append({6, 5});
            const auto raster = trial.raster();
            const auto progress = trial.progress();
            fail_after = allocation;
            output = trial.append({14, 5});
            fail_after = -1;
            if (!output.handled) {
                ++failures;
                check(trial.raster().same_pixels(raster) && trial.progress().input_samples == progress.input_samples &&
                          trial.progress().dabs_emitted == progress.dabs_emitted &&
                          trial.progress().last_dab_distance == progress.last_dab_distance,
                      "allocation failure after partial staged dabs retains raster and all spacing state");
            } else {
                complete = true;
                check(output.changed && trial.progress().dabs_emitted > progress.dabs_emitted,
                      "allocation sweep reaches a successful multi-dab publication");
                break;
            }
        }
        check(complete && failures >= 4, "event fault sweep exercises raster snapshots and dab writes");
        for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
            Raster source(24, 16, depth);
            auto config = runtime(1, 100);
            const Pixel color{12345, 23456, 34567, 32768};
            RasterStrokeSession stroke(source, config, color);
            check(stroke.begin({5, 6}).handled && stroke.finish({5, 6}).handled,
                  "all canonical depths accept the captured color session");
            const auto pixel = raster_stroke_surface_pixel(stroke.raster(), 5, 6);
            check(pixel.a == 65535, "Base copyback promotes any nonzero selected alpha after full scratch coverage");
            if (depth == 64)
                check(pixel.r == 12345 && pixel.g == 23456 && pixel.b == 34567,
                      "64-bit color survives8-bit coverage without RGB quantization");
            if (depth == 32)
                check(pixel == Pixel::rgba8(48, 91, 135), "32-bit copyback normalizes raw64 color high bytes");
            auto erased = source;
            if (depth >= 32)
                erased.set_pixel(5, 6, red);
            RasterStrokeSession pencil(erased, config, Pixel::rgba8(255, 255, 255, 1), {}, RasterStrokeSink::Color,
                                       Pixel{});
            check(pencil.begin({5, 6}).handled && pencil.finish({5, 6}).handled,
                  "Pencil preview marker has an independent finalcolor");
            if (depth >= 32)
                check(pencil.raster().pixel(5, 6) == Pixel{},
                      "Pencil same-color release erases rather than writing its alpha1 marker");
        }
        {
            auto config = runtime(1, 100);
            config.mask_enabled = true;
            Raster source(16, 8);
            source.set_pixel(3, 4, red);
            source.set_pixel(5, 4, red);
            RasterStrokeSession masked(source, config, Pixel::rgba8(0, 0, 255));
            masked.begin({3, 4});
            masked.finish({7, 4});
            check(masked.raster().pixel(3, 4) == Pixel::rgba8(0, 0, 255) &&
                      masked.raster().pixel(5, 4) == Pixel::rgba8(0, 0, 255) && masked.raster().pixel(4, 4) == Pixel{},
                  "MaskMode compares the captured target against Down color and preserves intervening holes");
            config.mask_alpha_only = true;
            source.set_pixel(5, 4, Pixel::rgba8(0, 255, 0));
            RasterStrokeSession alpha(source, config, Pixel::rgba8(0, 0, 255));
            alpha.begin({3, 4});
            alpha.finish({7, 4});
            check(alpha.raster().pixel(5, 4) == Pixel::rgba8(0, 0, 255),
                  "alpha reference mask ignores RGB differences at equal coverage");
        }
        {
            auto config = runtime(1, 100);
            config.operation_mode = 1;
            config.sampling_enabled = true;
            config.sampling_level = 4;
            RasterStrokeSession smooth(Raster(32, 24), config, red);
            check(smooth.begin({3, 5}).handled, "sampled stroke begins");
            for (Point p : {Point{8, 5}, Point{14, 9}, Point{20, 9}})
                check(smooth.append(p).handled, "sampled move materializes a private provisional curve");
            const auto preview = smooth.raster();
            std::stop_source stop;
            stop.request_stop();
            check(smooth.finish({25, 9}, 1, stop.get_token()).cancelled && smooth.raster().same_pixels(preview),
                  "cancelled sampled release preserves its previous private candidate");
            check(smooth.finish({25, 9}).handled && smooth.finished() && smooth.changed(),
                  "sampled release writes actual raster pixels");
            RasterStrokeSession replay(Raster(32, 24), config, red);
            replay.begin({3, 5});
            replay.append({8, 5});
            replay.append({14, 9});
            replay.append({20, 9});
            replay.finish({25, 9});
            check(replay.raster().same_pixels(smooth.raster()),
                  "sampled release is deterministic across cancelled preparation");
            config.stationary_repeat = true;
            RasterStrokeSession clocked(Raster(32, 24), config, red);
            clocked.begin({3, 5});
            clocked.append({8, 5});
            clocked.repeat({8, 5}, 101);
            clocked.append({14, 9});
            const auto clock_before = clocked.progress();
            clocked.repeat({14, 9}, 150);
            check(clocked.progress().last_repeat_ms == 101 &&
                      clocked.progress().input_samples == clock_before.input_samples,
                  "sampled movement preserves the stationary-repeat clock");
            RasterStrokeSession long_stroke(Raster(4096, 4096), config, red);
            long_stroke.begin({2, 2});
            check(long_stroke.append({2048, 2048}).handled && long_stroke.finish({4093, 4093}).handled &&
                      long_stroke.changed(),
                  "large diagonal sampled stroke completes within the bounded native material path");
        }
        {
            EraserSettings settings;
            settings.width_px = 1;
            settings.pattern_raw = 0;
            RasterStrokeTargetContext target;
            target.plane_family = 0x10000001;
            for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
                Raster source(8, 8, depth);
                RasterStrokeDab dab;
                dab.pattern = RasterStrokePattern::Square;
                dab.radius_pixels = .5;
                raster_stroke_pixels(source, {3, 3}, dab, Pixel::rgba8(12, 34, 56, 128));
                auto config = configure_eraser_stroke(settings, target);
                RasterStrokeSession erase(source, config, {}, {}, RasterStrokeSink::Eraser);
                erase.begin({3, 3});
                check(erase.finish({3, 3}).handled, "direct Eraser accepts canonical depth");
                if (depth == 16 || depth == 24)
                    check(erase.raster().same_pixels(source),
                          "native direct area-color adapter has no16/24 pixel writer");
                else
                    check(raster_stroke_surface_pixel(erase.raster(), 3, 3).a == 0,
                          "normal direct Eraser clears native coverage");
                target.alpha_plane = true;
                config = configure_eraser_stroke(settings, target);
                target.alpha_plane = false;
                RasterStrokeSession alpha(source, config, {}, {}, RasterStrokeSink::Eraser);
                alpha.begin({3, 3});
                alpha.finish({3, 3});
                const auto p = raster_stroke_surface_pixel(alpha.raster(), 3, 3);
                if (depth >= 32)
                    check(p.a == 0 && p.r == raster_stroke_surface_pixel(source, 3, 3).r,
                          "AlphaOnly high-depth Eraser clears alpha and preserves RGB");
                else if (depth <= 8)
                    check(p.a == 65535, "AlphaOnly low-depth native Do8 fills coverage");
                else
                    check(p == Pixel::rgba8(0, 0, 0), "AlphaOnly RGB/gray native Do24 writes opaque black");
            }
            Raster source(16, 16, 32, 288);
            RasterStrokeDab fill;
            fill.pattern = RasterStrokePattern::Square;
            fill.radius_pixels = 8;
            raster_stroke_pixels(source, {8, 8}, fill, red);
            auto config = configure_eraser_stroke(settings, target);
            config.surface_width = 8;
            config.surface_height = 8;
            config.surface_dpi = 144;
            config.copy_scale = 2;
            RasterStrokeSession up(source, config, {}, {}, RasterStrokeSink::Eraser);
            up.begin({3, 3});
            up.finish({3, 3});
            check(up.raster().pixel(6, 6) == Pixel{} && up.raster().pixel(7, 7) == Pixel{} &&
                      up.raster().pixel(5, 6) == red && up.raster().pixel(8, 7) == red,
                  "mixed-DPI Eraser expands the owner mask by integer scale");
            source.resolution = 72;
            RasterStrokeSession down(source, config, {}, {}, RasterStrokeSink::Eraser);
            down.begin({3, 3});
            down.finish({3, 3});
            check(down.raster().same_pixels(source) && !down.changed(),
                  "native area-mask downsampling returns no transfer");
            auto color = runtime(1, 100);
            color.copy_scale = 2;
            color.surface_dpi = 144;
            color.surface_width = 8;
            color.surface_height = 8;
            RasterStrokeSession clipped(Raster(16, 16, 32, 288), color, red);
            clipped.begin({3, 3});
            clipped.finish({3, 3});
            check(
                !clipped.changed(),
                "mixed-DPI color copies a scaled rectangle with identical source coordinates, not stretched coverage");
            RasterStrokeSession origin(Raster(16, 16, 32, 288), color, red);
            origin.begin({0, 0});
            origin.finish({0, 0});
            check(origin.raster().pixel(0, 0) == red && origin.raster().pixel(1, 1) == Pixel{},
                  "mixed-DPI copy retains one-to-one covered pixels inside mapped rectangle");
        }
        {
            AirbrushToolSettings settings;
            settings.width_px = 4;
            settings.interval = 100;
            const auto draw = [&](bool sampled, double y, int depth) {
                settings.sampling_on = sampled;
                auto cfg = configure_raster_stroke(settings, {});
                RasterStrokeSession s(Raster(40, 24, depth), cfg, red);
                check(s.begin({4, y}).handled && s.append({12, y}).handled && s.append({20, y}).handled &&
                          s.finish({28, y}).handled,
                      "fractional Airbrush path renders successfully");
                return s.raster();
            };
            for (int depth : {32, 64})
                for (bool sampled : {false, true}) {
                    const auto integer = draw(sampled, 8, depth), half = draw(sampled, 8.5, depth);
                    check(!integer.same_pixels(half),
                          "subpixel AA retains a half-pixel translation through both direct and sampled paths");
                    check(half.pixel(20, 10).a > integer.pixel(20, 10).a,
                          "fractional center moves coverage toward the lower boundary");
                }
            settings.sampling_on = false;
            const auto cfg = configure_raster_stroke(settings, {});
            RasterStrokeSession s(Raster(24, 20), cfg, red);
            s.begin({4, 8.5});
            const auto r = s.finish({12, 8.5});
            check(r.dabs_emitted == 3 && s.progress().last_dab_distance == 128,
                  "raw16 spacing emits centers4,8,12 at four-pixel intervals");
            Raster coverage(24, 20, 8);
            const auto dab = raster_stroke_dab(cfg, 1);
            for (double x : {4., 8., 12.})
                check(raster_stroke_pixels(coverage, {x, 8.5}, dab, Pixel::rgba8(0, 0, 0)).handled,
                      "independent fractional-center coverage oracle renders");
            for (int y = 0; y < 20; ++y)
                for (int x = 0; x < 24; ++x)
                    check(s.raster().pixel(x, y).a == coverage.pixel(x, y).a,
                          "raw16 walker matches independent analytic dab centers pixel-for-pixel");
            const auto wide = configure_raster_stroke(AirbrushToolSettings{}, {});
            RasterStrokeSession long_airbrush(Raster(4096, 4096), wide, red);
            check(long_airbrush.begin({0, 1}).handled && long_airbrush.finish({4095, 1}).handled &&
                      long_airbrush.changed(),
                  "default Airbrush4K event bills emitted dabs rather than every raw16 interpolation step");
            settings.interval = 0;
            RasterStrokeSession dense(Raster(24, 20), configure_raster_stroke(settings, {}), red);
            dense.begin({4, 8.5});
            check(dense.finish({8, 8.5}).dabs_emitted == 5,
                  "nonpositive subpixel interval uses the native one-pixel minimum spacing");
        }
        for (int unsupported = 0; unsupported < 3; ++unsupported) {
            auto config = runtime();
            if (unsupported == 0)
                config.sampling_enabled = true;
            else if (unsupported == 1)
                config.operation_mode = 3;
            else
                config.target_flags = 1;
            bool rejected = false;
            try {
                RasterStrokeSession invalid(original, config, red);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected, "unsupported pipeline branches fail explicitly before begin");
        }
        {
            Raster source(8, 8);
            source.set_pixel(1, 1, red);
            auto config = runtime(1, 25);
            config.pressure_on_opacity = true;
            config.stationary_repeat = true;
            RasterStrokeSession restore(source, config, red);
            restore.begin({1, 1}, .5);
            restore.repeat({1, 1}, 101, .5);
            restore.repeat({1, 1}, 202, 1);
            restore.repeat({1, 1}, 303, 1);
            restore.finish({1, 1});
            check(restore.raster().same_pixels(source) && !restore.changed(),
                  "stroke returning to its original pixels has no history candidate");
            source.tiles[{0, 0}] = nullptr;
            bool rejected = false;
            try {
                RasterStrokeSession invalid(source, config, red);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected, "malformed tile is rejected before the initial reference-color read");
        }
        {
            auto config = runtime(1, 100);
            config.stationary_repeat = true;
            RasterStrokeSession repeat(original, config, red);
            repeat.begin({4.2, 4.2});
            check(!repeat.repeat({4.2, 4.2}, 100).dabs_emitted && !repeat.changed(),
                  "exact100ms stationary event is suppressed");
            check(!repeat.repeat({4.1, 4.2}, 101).dabs_emitted,
                  "same quantized pixel is insufficient when the raw point changed");
            output = repeat.repeat({4.2, 4.2}, 101);
            check(output.dabs_emitted == 1 && repeat.progress().last_repeat_ms == 101 &&
                      repeat.progress().cumulative_distance == 0,
                  "mode2 stationary input after100ms emits first dab and restarts repeat clock");
            const auto accepted_count = repeat.progress().dabs_emitted;
            (void)repeat.raster();
            (void)repeat.progress();
            check(repeat.progress().dabs_emitted == accepted_count,
                  "reading preview without an input event never emits an autonomous repeat");
            check(!repeat.repeat({4.2, 4.2}, 201).dabs_emitted && repeat.repeat({4.2, 4.2}, 202).dabs_emitted == 1,
                  "repeat threshold restarts from the last accepted stationary event");
            repeat.append({8.2, 4.2});
            const auto moving = repeat.progress();
            output = repeat.repeat({8.2, 4.2}, 303);
            check(output.dabs_emitted == 1 && repeat.progress().cumulative_distance == moving.cumulative_distance &&
                      repeat.progress().last_dab_distance == moving.last_dab_distance &&
                      repeat.progress().material_dabs == 1,
                  "repeat resets material dab count while preserving cumulative and last-stamp distances");
            std::stop_source abort;
            abort.request_stop();
            const auto timer = repeat.progress().last_repeat_ms;
            check(repeat.repeat({8.2, 4.2}, 404, 1, abort.get_token()).cancelled &&
                      repeat.progress().last_repeat_ms == timer,
                  "cancelled repeat does not publish its timer restart");
            for (int interval : {0, -1}) {
                auto no_interval = runtime(4, interval);
                no_interval.stationary_repeat = true;
                RasterStrokeSession no_reset(original, no_interval, red);
                no_reset.begin({2, 4});
                check(no_reset.append({6, 4}).dabs_emitted == 5, "nonpositive interval emits each integer center");
                check(no_reset.repeat({6, 4}, 101).dabs_emitted == 1 && no_reset.progress().material_dabs == 6,
                      "stationary input increments the material count without resetting it");
            }
        }
        {
            auto config = runtime(1, 100);
            config.fade_step = 4;
            RasterStrokeSession fade(original, config, red);
            fade.begin({2, 10});
            fade.append({10, 10});
            check(fade.progress().dabs_emitted == 4 && fade.progress().fade_exhausted &&
                      fade.raster().pixel(2, 10).a == 65535 && fade.raster().pixel(3, 10).a == 191 * 257 &&
                      fade.raster().pixel(4, 10).a == 127 * 257 && fade.raster().pixel(5, 10).a == 63 * 257 &&
                      !fade.raster().pixel(6, 10).a,
                  "positive FadeStep emits seed,three-quarter,half,quarter strength then stops at four dabs");
            const auto frozen = fade.raster();
            fade.append({14, 10});
            fade.finish({14, 10});
            check(fade.finished() && fade.raster().same_pixels(frozen) && fade.progress().dabs_emitted == 4,
                  "exhausted fade stops subsequent writes while allowing gesture completion");
            config.pressure_on_opacity = true;
            config.pressure_off_copy_mode = false;
            config.stationary_repeat = true;
            RasterStrokeSession seeded(original, config, red);
            seeded.begin({2, 12}, 0.8);
            seeded.append({3, 12}, 0.4);
            const auto initial = seeded.progress().fade_initial_strength;
            const auto distance = seeded.progress().cumulative_distance;
            output = seeded.repeat({3, 12}, 101, 0.2);
            check(output.dabs_emitted == 1 && seeded.progress().fade_initial_strength == initial &&
                      seeded.progress().material_dabs == 1 && seeded.progress().cumulative_distance == distance &&
                      seeded.raster().pixel(3, 12).a == 204 * 257,
                  "repeat resets fade count after initialization and retains the original opacity-pressure seed");
            RasterStrokeSession zero_seed(original, config, red);
            zero_seed.begin({2, 14}, 0);
            output = zero_seed.append({3, 14}, 0.8);
            check(!output.dabs_emitted && zero_seed.progress().cumulative_distance == 0,
                  "fade ignores a material whose initial sample is at most0.01");
            output = zero_seed.append({7, 14}, 0.8);
            check(output.dabs_emitted == 4 && zero_seed.progress().fade_initial_strength > 0.79,
                  "next material can initialize fade after its input pressure becomes positive");
        }
        for (int depth : {32, 64}) {
            AirbrushToolSettings settings;
            settings.width_px = 4;
            const auto config = configure_raster_stroke(settings, RasterStrokeTargetContext{});
            RasterStrokeSession air(Raster(16, 16, depth), config, Pixel::rgba8(255, 0, 0, 128));
            air.begin({3, 3});
            air.append({7, 3});
            air.finish({9, 3});
            check(air.finished() && air.changed() && air.raster().pixel(5, 3).a > 0,
                  "default Airbrush AA/Blend packet reaches the final 32/64-bit dab writer");
        }
        for (int depth : {32, 64}) {
            Raster painted(32, 16, depth);
            fill_rectangle(painted, {0, 0, 32, 16}, red);
            auto config = runtime(1, 100);
            RasterStrokeSession erase(painted, config, red, {}, RasterStrokeSink::Eraser);
            output = erase.begin({4, 5});
            check(output.handled && !output.changed && erase.raster().same_pixels(painted),
                  "Eraser begin captures source without writing");
            output = erase.finish({4, 5});
            check(output.changed && erase.raster().pixel(4, 5) == Pixel{} && erase.raster().pixel(5, 5) == red &&
                      erase.dirty() == Rect{4, 5, 1, 1} && painted.pixel(4, 5) == red,
                  "Eraser click clears canonical transparent white through isolated sink and COW source");
            RasterStrokeSession default_color(painted, config, red),
                explicit_color(painted, config, red, {}, RasterStrokeSink::Color);
            default_color.begin({4, 5});
            default_color.finish({4, 5});
            explicit_color.begin({4, 5});
            explicit_color.finish({4, 5});
            check(!default_color.changed() && default_color.raster().same_pixels(explicit_color.raster()),
                  "default Color sink remains unchanged and does not inherit erase behavior");
            RasterStrokeSession pairs(painted, runtime(1, 1000), red, {}, RasterStrokeSink::Eraser);
            pairs.begin({2, 3});
            pairs.append({3, 3});
            pairs.append({4, 3});
            pairs.finish({4, 3});
            check(pairs.raster().pixel(2, 3) == Pixel{} && pairs.raster().pixel(3, 3) == Pixel{} &&
                      pairs.raster().pixel(4, 3) == Pixel{} && pairs.progress().dabs_emitted == 3 &&
                      pairs.progress().cumulative_distance == 0,
                  "Eraser fresh renderer stamps each move/release pair origin despite wide spacing");
            auto samepoint_config = config;
            samepoint_config.pressure_on = true;
            samepoint_config.pressure_off_copy_mode = false;
            RasterStrokeSession samepoint(painted, samepoint_config, red, {}, RasterStrokeSink::Eraser);
            samepoint.begin({7, 3}, 1);
            output = samepoint.append({7, 3}, 0.25);
            check(output.dabs_emitted == 1 && samepoint.raster().pixel(7, 3) == Pixel{} &&
                      samepoint.progress().previous_strength == 0.25f && samepoint.progress().input_samples == 2,
                  "Eraser same-point move finalizes a pair and reseeds its new pressure");
            auto taper = runtime(4, 50);
            taper.pressure_on = true;
            taper.pressure_off_copy_mode = false;
            RasterStrokeSession eraser_pressure(painted, taper, Pixel::rgba8(0, 255, 0), {}, RasterStrokeSink::Eraser);
            eraser_pressure.begin({2, 8}, 1);
            eraser_pressure.append({6, 8}, 0);
            eraser_pressure.finish({8, 8}, 1);
            check(eraser_pressure.raster().pixel(2, 6) == Pixel{} && eraser_pressure.raster().pixel(6, 7) == red &&
                      eraser_pressure.raster().pixel(6, 8) == Pixel{} &&
                      eraser_pressure.progress().previous_strength == 0,
                  "Eraser shares size-pressure interpolation and release zero taper without consuming color");
            RasterStrokeSession erased_mask(painted, config, red, project_selection(selected, {0, 0}, 32, 16),
                                            RasterStrokeSink::Eraser);
            erased_mask.begin({2, 5});
            erased_mask.append({10, 5});
            erased_mask.finish({10, 5});
            check(erased_mask.raster().pixel(4, 5) == Pixel{} && erased_mask.raster().pixel(8, 5) == Pixel{} &&
                      erased_mask.raster().pixel(6, 5) == red && erased_mask.dirty() == Rect{4, 5, 5, 1},
                  "Eraser sink preserves selection holes in shared walker");
            const auto erase_preview = erased_mask.raster();
            const auto erase_progress = erased_mask.progress();
            RasterStrokeSession stopped(painted, config, red, {}, RasterStrokeSink::Eraser);
            stopped.begin({2, 5});
            stopped.append({6, 5});
            const auto before_stop = stopped.raster();
            const auto count = stopped.progress().input_samples;
            output = stopped.append({10, 5}, 1, stop.get_token());
            check(output.cancelled && !output.changed && stopped.raster().same_pixels(before_stop) &&
                      stopped.progress().input_samples == count,
                  "stopped Eraser event preserves previous scratch and all walker state");
            erased_mask.cancel();
            check(erased_mask.raster().same_pixels(painted) && !erased_mask.changed() &&
                      erase_progress.dabs_emitted > 0 && !erase_preview.same_pixels(painted),
                  "Eraser cancel restores complete source without allocation");
        }
        for (int unsupported = 0; unsupported < 10; ++unsupported) {
            auto config = runtime();
            switch (unsupported) {
            case 0:
                config.circle_antialias = true;
                break;
            case 1:
                config.subpixel_coordinates = true;
                break;
            case 2:
                config.hardness = 99;
                break;
            case 3:
                config.fade_step = 1;
                break;
            case 4:
                config.stationary_repeat = true;
                break;
            case 5:
                config.pressure_on_opacity = true;
                break;
            case 6:
                config.terminal = RasterStrokeTerminal::Blend;
                break;
            case 7:
                config.writeback = RasterStrokeWriteback::Blend;
                break;
            case 8:
                config.writeback_mode_raw = 1;
                break;
            case 9:
                config.pattern = static_cast<RasterStrokePattern>(99);
                break;
            }
            bool rejected = false;
            try {
                RasterStrokeSession invalid(original, config, red, {}, RasterStrokeSink::Eraser);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected, "Eraser rejects unverified soft/AA/opacity/color writer packet before begin");
        }
        std::cout << checks << " raster stroke session checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        fail_after = -1;
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
