#include "retas/viewport.hpp"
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
using retas::NativeViewport;
using retas::ViewPoint;
template <class Operation> void rejected_unchanged(NativeViewport& view, Operation operation) {
    const auto before = view;
    bool rejected = false;
    try {
        operation();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected && view == before, "invalid viewport change rejects without publishing partial geometry");
}
}  // namespace
int main() {
    try {
        check(retas::truncate_view_point(-0.9, 2.9) == ViewPoint{0, 2},
              "raw input truncates toward zero before document mapping");
        check(retas::truncate_view_point(-1.9, -2.9) == ViewPoint{-1, -2}, "negative raw samples are not floored");
        for (double value :
             {std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN(), 2147483648.0}) {
            bool rejected = false;
            try {
                (void)retas::truncate_view_point(value, 0);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected, "nonfinite or overflowing raw input is rejected before integer conversion");
        }
        // Remote PaintMan6.6.0 CHS,2340x1654/144dpi blank, drawable origin(28,181).
        // Physical click(750,650) and held Ctrl drag(+200,+100), then HAND(+50,+30).
        NativeViewport original({2340, 1654}, {2340, 1654});
        original.set_zoom(8192, ViewPoint{722, 469});
        check(original.scroll() == ViewPoint{274, 111},
              "original Windows mouse zoom golden centers the click at200 percent");
        original.drag_from(original.scroll(), {722, 469}, {922, 569});
        check(original.scroll() == ViewPoint{74, 11},
              "original Ctrl borrowed HAND golden retains captured scroll minus raw pointer delta");
        original.drag_from(original.scroll(), {922, 569}, {972, 599});
        check(original.scroll() == ViewPoint{24, 0},
              "original primary HAND golden clamps vertical scroll after final release displacement");
        original.set_zoom(4096, ViewPoint{398, 240});
        check(original.scroll() == ViewPoint{} && original.zoom_units() == 4096,
              "original Alt zoom-out golden clamps fitting artwork to zero scroll");
        NativeViewport even({128, 80}, {256, 160});
        check(even.origin() == ViewPoint{63, 39} && even.focus() == ViewPoint{65, 41},
              "native corner UnionRect includes its extra pixel in even-page centering");
        NativeViewport diagonal({640, 400}, {256, 160}, 684, {45});
        check(diagonal.horizontal().center == 66 && diagonal.vertical().center == 18 &&
                  diagonal.focus() == ViewPoint{322, 203},
              "45 degree quantized matrix and transformed corner bbox retain native reduced-zoom focus");
        NativeViewport quarter({640, 400}, {256, 160}, 4096, {90});
        check(quarter.horizontal().max_scroll == 145 && quarter.vertical().max_scroll == 481,
              "rotated scrollbar ranges use transformed bbox extent including max corner pixel");
        NativeViewport flipped({640, 400}, {256, 160}, 4096, {0, true});
        check(flipped.horizontal().max_scroll == 384 && flipped.vertical().max_scroll == 240 &&
                  flipped.layer_move_mapper().matrix == retas::FixedViewMatrix{-4096, 0, 0, 4096, 640 << 12, 0},
              "flip-only keeps angle-zero ranges and stores transpose inverse translation");
        NativeViewport outside({128, 80}, {256, 160}, 4096, {0, false, false, true});
        check(outside.horizontal().center == 192 && outside.vertical().center == 120,
              "ScrollOutOfImage uses native three-quarter centering preference");
        NativeViewport odd({101, 81}, {200, 160});
        check(odd.origin() == ViewPoint{49, 39} && odd.scroll() == ViewPoint{0, 0},
              "odd page dimensions use integer centering, not a half-pixel origin");
        check(odd.focus() == ViewPoint{51, 41},
              "initial clamp refreshes stored focus from the integer viewport center");
        odd.scroll_by({20, -20});
        check(odd.scroll() == ViewPoint{0, 0}, "a page fitting inside the viewport cannot pan in ordinary native mode");
        NativeViewport half({2, 2}, {2, 2}, 6144);
        check(half.horizontal().scaled_page == 3 && half.horizontal().max_scroll == 1 &&
                  half.origin() == ViewPoint{-1, -1},
              "150 percent focus centering uses explicit half-away scroll rounding");
        check(half.layer_move_point({0, 0}) == ViewPoint{1, 1},
              "LYMV consumes the centered scroll phase rather than a guessed centered origin");
        NativeViewport reduced({3, 3}, {2, 2}, 2048);
        check(reduced.horizontal().scaled_page == 1 && reduced.horizontal().center == 0 &&
                  reduced.focus() == ViewPoint{2, 2},
              "scaled-page half ties use rtMulDiv, separately from focus scroll rounding");
        NativeViewport scrolling({300, 200}, {100, 80});
        check(scrolling.scroll() == ViewPoint{100, 60} && scrolling.focus() == ViewPoint{150, 100},
              "fresh enlarged page centers its integer document focus");
        scrolling.scroll_by({20, -20});
        check(scrolling.scroll() == ViewPoint{120, 40} && scrolling.focus() == ViewPoint{170, 80},
              "relative scroll updates the saved document focus");
        scrolling.scroll_to({999, -99});
        check(scrolling.scroll() == ViewPoint{200, 0} && scrolling.focus() == ViewPoint{250, 40},
              "scroll clamps to maximum-exclusive minus viewport extent");
        scrolling.resize({200, 80});
        check(scrolling.scroll() == ViewPoint{100, 0} && scrolling.focus() == ViewPoint{200, 40},
              "resize clamps the old focus and then saves the resulting focus");
        const auto initial = scrolling.scroll();
        scrolling.drag_from(initial, {10, 20}, {30, 15});
        check(scrolling.scroll() == ViewPoint{80, 5},
              "hand drag uses initial scroll minus the raw pointer displacement");
        scrolling.drag_from(initial, {10, 20}, {15, 20});
        check(scrolling.scroll() == ViewPoint{95, 0}, "hand drag uses the original baseline on every event");
        NativeViewport zoomed({100, 100}, {100, 100});
        zoomed.set_zoom(8192, ViewPoint{25, 25});
        check(zoomed.scroll() == ViewPoint{0, 0} && zoomed.focus() == ViewPoint{25, 25} &&
                  zoomed.client_point({25, 25}) == ViewPoint{50, 50},
              "native point zoom recenters the old integer document anchor");
        zoomed.set_zoom(12288);
        check(zoomed.scroll() == ViewPoint{25, 25} && zoomed.focus() == ViewPoint{25, 25},
              "anchorless zoom preserves the saved focus");
        auto same_scale = zoomed;
        same_scale.set_zoom(12288, ViewPoint{80, 80});
        check(same_scale.scroll() == ViewPoint{55, 55} && same_scale.focus() == ViewPoint{35, 35},
              "explicit anchor may recenter even when the zoom units do not change");
        NativeViewport phases({100, 100}, {200, 200}, 8192);
        check(phases.origin() == ViewPoint{0, 0}, "200 percent phase fixture has identity origin");
        check(phases.layer_move_point({0, 0}) == ViewPoint{0, 0} &&
                  phases.layer_move_point({1, -1}) == ViewPoint{0, 0} &&
                  phases.layer_move_point({2, -2}) == ViewPoint{1, -1} &&
                  phases.layer_move_point({3, -3}) == ViewPoint{1, -1},
              "adjacent view pixels alternate zero and one document increments with half ties toward zero");
        check(phases.layer_move_point({524288, -524289}) == ViewPoint{-262144, 262143} &&
                  phases.layer_move_point({1048576, 0}) == ViewPoint{0, 0},
              "identity fixed matrix retains defined int32 wrapping before arithmetic shift");
        NativeViewport snap_scale({400, 400}, {200, 200}, 2048);
        check(snap_scale.snap_client_point({1, -1}) == ViewPoint{} &&
                  snap_scale.snap_client_point({3, -3}) == ViewPoint{1, -1},
              "snap forward scale rounds half ties toward zero before fixed matrix and view origin");
        check(phases.snap_client_point({262144, -262145}) == ViewPoint{-524288, 524286},
              "snap forward identity matrix retains int32 wrapping after scale rounding");
        retas::NativePointMap rotated{4096, {10, 20}, {3, 4}, {0, -4096, 4096, 0, 0, 0}};
        check(rotated.map({3, 4}) == ViewPoint{-20, 10},
              "fixed rotation consumes the translated raw point before zoom conversion");
        rotated.matrix = {-4096, 0, 0, 4096, 0, 0};
        check(rotated.map({3, 4}) == ViewPoint{-10, 20}, "fixed horizontal flip preserves the other axis");
        retas::NativePointMap fractional{2048, {}, {}, {2048, 0, 0, 4096, 0, 0}};
        check(fractional.map({1, 0}) == ViewPoint{0, 0} && fractional.map({-1, 0}) == ViewPoint{-2, 0},
              "arithmetic fixed-point shift precedes zoom division and floors negative fractions");
        fractional.matrix.tx = 2048;
        check(fractional.map({1, 0}) == ViewPoint{2, 0}, "fixed translation participates before the arithmetic shift");
        NativeViewport quirk({100, 100}, {100, 100}, 4097);
        check(quirk.origin() == ViewPoint{0, 0} && quirk.layer_move_point({-1, -1}) == ViewPoint{1, 1},
              "native negative near-integer rounding remains visible in LYMV mapping");
        rejected_unchanged(zoomed, [&] { zoomed.set_zoom(0); });
        rejected_unchanged(zoomed, [&] { zoomed.resize({-1, 100}); });
        NativeViewport huge({std::numeric_limits<int>::max(), 100}, {100, 100});
        rejected_unchanged(huge, [&] { huge.set_zoom(8192); });
        rejected_unchanged(zoomed, [&] { zoomed.scroll_by({std::numeric_limits<int>::max(), 0}); });
        rejected_unchanged(zoomed, [&] { zoomed.drag_from({0, 0}, {std::numeric_limits<int>::max(), 0}, {-1, 0}); });
        check(zoomed.layer_move_point({std::numeric_limits<int>::max(), 0}) == ViewPoint{8, 8},
              "native integer input addition wraps without C++ signed-overflow undefined behavior");
        retas::NativePointMap guide;
        check(guide.guide_point({27, 32}, {22, 22}) == ViewPoint{5, 10},
              "Guide creation removes the owner rectangle origin before projection");
        guide.zoom_units = 8192;
        check(guide.guide_point({1, -1}, {}) == ViewPoint{} && guide.guide_point({2, -2}, {}) == ViewPoint{1, -1},
              "Guide rounds half ties only after the complete continuous projection");
        check(guide.guide_point({524288, 0}, {}) == ViewPoint{262144, 0} &&
                  guide.map({524288, 0}) == ViewPoint{-262144, 0},
              "Guide floating matrix multiplication remains distinct from LYMV fixed integer wrap");
        guide = {2048, {}, {}, {2048, 0, 0, 4096, 0, 0}};
        check(guide.guide_point({1, -1}, {}) == ViewPoint{1, -2} && guide.guide_point({-1, 0}, {}) == ViewPoint{-1, 0},
              "Guide keeps fractional fixed coefficients without the LYMV arithmetic shift");
        guide.matrix.tx = 2048;
        guide.matrix.ty = -2048;
        check(guide.map_continuous({1, 0}) == retas::ContinuousViewPoint{2, -1},
              "Guide fixed translation participates before both scale factors and zoom division");
        guide = {4096, {10, 20}, {3, 4}, {0, -4096, 4096, 0, 0, 0}};
        check(guide.guide_point({25, 26}, {22, 22}) == ViewPoint{-20, 10},
              "Guide rotation follows the same scroll/center fields with continuous arithmetic");
        guide = {4096, {std::numeric_limits<int>::min(), 0}, {1, 0}, {}};
        check(guide.map_continuous({1, 0}) == retas::ContinuousViewPoint{2147483648.0, 0},
              "Guide wraps scroll-minus-center before adding the floating input");
        bool rejected = false;
        try {
            (void)guide.guide_point({1, 0}, {});
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "Guide integer output rejects overflow even when the continuous result is finite");
        guide = {16384, {}, {}, {}};
        check(guide.guide_point({std::numeric_limits<int>::max(), 0}, {std::numeric_limits<int>::min(), 0}) ==
                  ViewPoint{1073741824, 0},
              "Guide owner rectangle subtraction does not wrap through int32");
        std::cout << checks << " native viewport checks passed\n";
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
