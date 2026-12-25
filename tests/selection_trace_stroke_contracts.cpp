#include "retas/selection_trace_stroke.hpp"
#include "retas/capacity.hpp"
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>

namespace {
int checks{};
long fail_after = -1, stop_after = -1;
std::stop_source* allocation_stop{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
retas::RasterStrokeRuntime runtime(int width = 1, bool pressure = false) {
    retas::BrushToolSettings settings;
    settings.width_px = width;
    settings.interval = 15;
    settings.pattern_raw = 0;
    settings.pressure_on = pressure;
    return retas::configure_raster_stroke(settings, retas::RasterStrokeTargetContext{});
}
bool same(const retas::BinaryMask& a, const retas::BinaryMask& b) {
    if (a.width() != b.width() || a.height() != b.height())
        return false;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x)
            if (a.test(x, y) != b.test(x, y))
                return false;
    return true;
}
}  // namespace
void* operator new(std::size_t size) {
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (stop_after == 0 && allocation_stop) {
        stop_after = -1;
        allocation_stop->request_stop();
    } else if (stop_after > 0)
        --stop_after;
    if (auto* p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        using namespace retas;
        TraceStrokeSession click(32, 16, runtime());
        auto result = click.begin({4, 5});
        check(result.handled && !result.changed && click.active() && !click.mask().test(4, 5) &&
                  click.renderer_dirty() == Rect{},
              "begin only seeds an empty independent one-bit material");
        result = click.finish({4, 5});
        check(result.handled && result.changed && result.dabs_emitted == 1 && click.finished() &&
                  click.mask().test(4, 5) && !click.mask().test(5, 5) && click.renderer_dirty() == Rect{4, 5, 1, 1} &&
                  click.commit_bounds() == Rect{4, 5, 2, 2},
              "integer click marks one bit and expands renderer right/bottom for commit");
        check(click.progress().previous_strength == 0, "pressure-off trace final sample is literal zero");
        check(!click.append({5, 5}).handled && !click.begin({5, 5}).handled,
              "finished trace cannot restart or accept moves");
        TraceStrokeSession line(32, 16, runtime());
        line.begin({2, 3});
        line.append({8, 3});
        line.finish({10, 3});
        check(line.renderer_dirty() == Rect{2, 3, 9, 1} && line.commit_bounds() == Rect{2, 3, 10, 2},
              "line geometric dirty and final commit extension remain distinct");
        for (int x = 2; x <= 10; ++x)
            check(line.mask().test(x, 3) && !line.mask().test(x, 2) && !line.mask().test(x, 4),
                  "integer line has one-bit width with no RGBA threshold");
        auto circle_runtime = runtime(3);
        circle_runtime.pattern = RasterStrokePattern::Circle;
        TraceStrokeSession circle(16, 16, circle_runtime);
        circle.begin({5, 5});
        circle.finish({5, 5});
        check(circle.mask().test(5, 4) && circle.mask().test(4, 5) && circle.mask().test(5, 5) &&
                  circle.mask().test(6, 5) && circle.mask().test(5, 6) && !circle.mask().test(4, 4) &&
                  circle.renderer_dirty() == Rect{4, 4, 3, 3},
              "native diameter3 circle uses cross spans but full geometric dirty rectangle");
        TraceStrokeSession clipped_circle(16, 16, circle_runtime);
        clipped_circle.begin({-1, -1});
        clipped_circle.finish({-1, -1});
        check(!clipped_circle.mask().test(0, 0) && clipped_circle.renderer_dirty() == Rect{0, 0, 1, 1} &&
                  clipped_circle.commit_bounds() == Rect{0, 0, 2, 2},
              "clipped circle corner reports geometric dirty even when no mask bit is selected");
        TraceStrokeSession pressure(32, 16, runtime(4, true));
        pressure.begin({4, 8}, 0);
        pressure.finish({8, 8}, 0);
        check(pressure.progress().previous_strength == 1 && pressure.mask().test(8, 7) && pressure.mask().test(8, 9),
              "SLTR PressureOn finish uses literal1 and widens endpoint instead of Brush zero taper");
        TraceStrokeSession off(32, 16, runtime(4));
        off.begin({4, 8}, 0);
        off.finish({8, 8}, 0);
        check(off.progress().previous_strength == 0 && off.mask().test(4, 6) && off.mask().test(8, 8) &&
                  !off.mask().test(8, 9),
              "pressure-off Trace seeds full width but fixed renderer pressure tapers its literal-zero release");
        TraceStrokeSession anchor(32, 16, runtime(4, true));
        anchor.begin({4, 4}, 1);
        result = anchor.append({4, 4}, 0.5);
        check(result.dabs_emitted == 1 && anchor.progress().input_samples == 2 &&
                  anchor.progress().previous_strength == 0.5f,
              "duplicate initial anchor is processed and updates accepted pressure");
        anchor.append({8, 4}, 0.25);
        const auto progress = anchor.progress();
        result = anchor.append({8, 4}, 0.75);
        check(!result.dabs_emitted && anchor.progress().input_samples == progress.input_samples &&
                  anchor.progress().previous_strength == 0.25f,
              "duplicate nonanchor move is skipped without changing pressure");
        anchor.append({4, 4}, 0.75);
        const auto count = anchor.progress().input_samples;
        anchor.append({4, 4}, 0.1);
        check(anchor.progress().input_samples == count + 1 && anchor.progress().previous_strength == float(0.1),
              "returning to anchor retains its duplicate exception");
        TraceStrokeSession carry(32, 32, runtime(20));
        carry.begin({10, 10});
        carry.append({11, 10});
        carry.append({12, 10});
        result = carry.finish({12, 10});
        check(carry.progress().dabs_emitted == 1 && carry.progress().cumulative_distance == 2 &&
                  result.dabs_emitted == 0 && carry.finished(),
              "trace carries spacing across pairs and finishes successfully even when final pair emits nothing");
        TraceStrokeSession outside(16, 16, runtime());
        outside.begin({-20, -20});
        result = outside.finish({-20, -20});
        check(result.handled && outside.finished() && outside.renderer_dirty() == Rect{} &&
                  outside.commit_bounds() == Rect{0, 0, 1, 1},
              "off-carrier empty trace retains native zero-rectangle right/bottom increment");
        outside.cancel();
        check(!outside.finished() && outside.commit_bounds() == Rect{} && outside.renderer_dirty() == Rect{},
              "cancelled empty trace cannot expose a committable1x1 request");
        const auto painted = line.mask();
        line.cancel();
        check(!line.mask().test(4, 3) && painted.test(4, 3) && !line.finished() && line.commit_bounds() == Rect{},
              "cancel clears independent mask while existing copied snapshots survive");
        std::stop_source stop;
        stop.request_stop();
        TraceStrokeSession stopped(16, 16, runtime());
        check(stopped.begin({1, 1}, 1, stop.get_token()).cancelled && !stopped.active(),
              "pre-cancelled begin does not activate session");
        stopped.begin({1, 1});
        stopped.append({4, 1});
        const auto mask_before = stopped.mask();
        const auto before = stopped.progress();
        result = stopped.finish({8, 1}, 1, stop.get_token());
        check(result.cancelled && same(stopped.mask(), mask_before) &&
                  stopped.progress().input_samples == before.input_samples && stopped.active(),
              "cancelled finish preserves prior mask and active state for explicit cancel");
        std::stop_source late;
        allocation_stop = &late;
        stop_after = 2;
        result = stopped.append({8, 1}, 1, late.get_token());
        allocation_stop = nullptr;
        stop_after = -1;
        check(result.cancelled && !result.changed && result.dirty == Rect{} && same(stopped.mask(), mask_before) &&
                  stopped.progress().input_samples == before.input_samples,
              "stop requested during staging allocation does not publish mask or renderer state");
        int failures = 0;
        bool success = false;
        for (long n = 0; n < 20; ++n) {
            TraceStrokeSession trial(32, 16, runtime());
            trial.begin({2, 5});
            trial.append({5, 5});
            const auto snapshot = trial.mask();
            const auto state = trial.progress();
            const auto dirty = trial.renderer_dirty();
            fail_after = n;
            result = trial.append({12, 5});
            fail_after = -1;
            if (!result.handled) {
                ++failures;
                check(same(trial.mask(), snapshot) && trial.progress().input_samples == state.input_samples &&
                          trial.progress().dabs_emitted == state.dabs_emitted && trial.renderer_dirty() == dirty,
                      "allocation failure preserves all committed mask and spacing state");
            } else {
                success = true;
                check(result.changed && trial.mask().test(12, 5), "allocation sweep reaches successful staged event");
                break;
            }
        }
        check(success && failures >= 3, "allocation sweep exercises shared block and both mask vectors");
        TraceStrokeSession boundary(16, 16, runtime());
        check(boundary.begin({10'000'000, -10'000'000}).handled, "inclusive trace sample bounds were rejected");
        TraceStrokeSession hostile(16, 16, runtime());
        hostile.begin({1, 1});
        for (Point point : {Point{1.5, 1}, Point{10'000'001, 1}, Point{1, -10'000'001},
                            Point{std::numeric_limits<double>::infinity(), 1}}) {
            result = hostile.append(point);
            check(!result.handled && hostile.progress().input_samples == 1 && !hostile.mask().test(1, 1),
                  "fractional or hostile points fail before event publication");
        }
        for (int field = 0; field < 12; ++field) {
            auto config = runtime();
            if (field == 0)
                config.sampling_enabled = true;
            else if (field == 1)
                config.operation_mode = 1;
            else if (field == 2)
                config.circle_antialias = true;
            else if (field == 3)
                config.hardness = 99;
            else if (field == 4)
                config.interval = 25;
            else if (field == 5)
                config.pressure_on_opacity = true;
            else if (field == 6)
                config.mask_enabled = true;
            else if (field == 7)
                config.fade_step = 1;
            else if (field == 8)
                config.stationary_repeat = true;
            else if (field == 9)
                config.radius_pixels = std::numeric_limits<double>::quiet_NaN();
            else if (field == 10)
                config.spacing_factor = 0.25;
            else
                config.target_flags = 1;
            bool rejected = false;
            try {
                TraceStrokeSession invalid(16, 16, config);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected, "unsupported trace parameter packet is rejected explicitly");
        }
        for (auto [w, h] : {std::pair{capacity::extent + 1, 1}, std::pair{1, capacity::extent + 1}}) {
            bool oversized = false;
            try {
                TraceStrokeSession invalid(w, h, runtime());
            } catch (const std::invalid_argument&) {
                oversized = true;
            }
            check(oversized, "unrepresentable carrier extent was accepted");
        }
        std::cout << checks << " selection trace stroke checks passed\n";
    } catch (const std::exception& e) {
        fail_after = -1;
        stop_after = -1;
        allocation_stop = nullptr;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
