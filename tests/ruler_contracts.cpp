#include "retas/ruler.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
const retas::RulerTick& tick(const std::vector<retas::RulerTick>& ticks, int millimeters) {
    const auto found =
        std::find_if(ticks.begin(), ticks.end(), [&](const auto& t) { return t.millimeters == millimeters; });
    if (found == ticks.end())
        throw std::runtime_error("missing ruler tick");
    return *found;
}
}  // namespace
int main() {
    try {
        retas::RulerAxis axis;
        axis.extent = 200;
        axis.offset = 100;
        auto ticks = retas::ruler_ticks(axis);
        check(std::count_if(ticks.begin(), ticks.end(), [](auto t) { return t.millimeters == 0; }) == 2,
              "native positive and negative passes both paint zero");
        check(tick(ticks, 1) == retas::RulerTick{106, 1, 4, false} &&
                  tick(ticks, -1) == retas::RulerTick{94, -1, 4, false},
              "144dpi 1mm ticks quantize to six pixels in both directions");
        check(tick(ticks, 5) == retas::RulerTick{128, 5, 8, false} && tick(ticks, -5).position == 72,
              "fifth minor is eight pixels tall at a quantized 28px distance");
        check(tick(ticks, 10) == retas::RulerTick{157, 10, 22, true} &&
                  tick(ticks, -10) == retas::RulerTick{43, -10, 22, true},
              "major period ten uses signed mm labels");
        axis.native_zoom_units = 819;
        axis.offset = 0;
        ticks = retas::ruler_ticks(axis);
        check(tick(ticks, 5).position == 6 && !tick(ticks, 5).major && tick(ticks, 50).major,
              "small zoom selects a five-mm step and labels step times ordinal");
        axis.native_zoom_units = 4 * 4096;
        ticks = retas::ruler_ticks(axis);
        check(tick(ticks, 5).major && tick(ticks, 5).position == 112, "20px to 49px first gap selects period five");
        axis.native_zoom_units = 10 * 4096;
        ticks = retas::ruler_ticks(axis);
        check(tick(ticks, 2).major && tick(ticks, 2).position == 110, "50px first gap selects period two");
        axis.native_zoom_units = 4096;
        axis.origin = {10, 0, 144};
        axis.dpi = 288;
        axis.offset = 30;
        ticks = retas::ruler_ticks(axis);
        check(tick(ticks, 0).position == 50,
              "typed origin converts with ruler dialog DPI instead of its stored reference DPI");
        check(tick(ticks, 1).position == 61, "ruler unit remains mm at a different dialog DPI");
        axis.reverse = true;
        axis.page_size = 100;
        ticks = retas::ruler_ticks(axis);
        check(tick(ticks, 0).position == 110 && tick(ticks, -1).position == 121,
              "reversed ruler uses page minus origin and flips only labels");
        axis = {};
        axis.extent = 57;
        ticks = retas::ruler_ticks(axis);
        check(tick(ticks, 10).position == axis.extent, "core emits the far-edge tick for the bitmap clip to discard");
        axis.extent = 100;
        axis.offset = -100;
        ticks = retas::ruler_ticks(axis);
        check(tick(ticks, 20).position == 13 &&
                  std::none_of(ticks.begin(), ticks.end(), [](auto t) { return t.position < 0; }),
              "offscreen zero skips early ticks until the positive pass enters the strip");
        axis = {};
        check(retas::ruler_pixel_position(524288, axis) == -524288,
              "native ruler projection retains int32 multiply wrapping");
        axis.native_zoom_units = 2048;
        check(retas::ruler_pixel_position(1, axis) == 0 && retas::ruler_pixel_position(-1, axis) == 0,
              "half-pixel ties use native legacy rounding toward zero");
        axis.native_zoom_units.reset();
        axis.scale = 1.5;
        axis.offset = 0.25;
        check(retas::ruler_pixel_position(1, axis) == 2,
              "fractional Canvas extension preserves its continuous projection before final rounding");
        axis.extent = 0;
        check(retas::ruler_ticks(axis).empty(), "empty drawable has no ruler ticks");
        axis.extent = 100;
        axis.dpi = 0;
        bool rejected = false;
        try {
            retas::ruler_ticks(axis);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "invalid runtime DPI is rejected without an unbounded tick loop");
        std::cout << "PASS " << checks << " ruler contracts\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << "\n";
        return 1;
    }
}
