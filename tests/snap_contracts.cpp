#include "retas/snap.hpp"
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
retas::GuideRecord line(double value, int orientation = 1) {
    return {{value, 0, 100}, orientation, 0};
}
}  // namespace
int main() {
    try {
        using namespace retas;
        check(snap_radius(1) == 16 && snap_radius(2) == 8 && snap_radius(.5) == 32,
              "snap radius scales in document pixels");
        check(snap_radius(1.5) == 11 && snap_radius(64) == 1,
              "snap multiplies inverse zoom by sixteen before legacy rounding and zero fallback");
        check(snap_radius(32) == 1, "exact half radius rounds to zero before the one-pixel fallback");
        auto guide = make_guide(100);
        auto grid = make_grid(100);
        guide.records = {line(10)};
        {
            const double zoom = 4228.0 / 4096;
            auto edge = guide;
            edge.records = {line(25, 0)};
            check(snap_radius(zoom, StylosInputPlatform::Win32) == 15 &&
                      snap_radius(zoom, StylosInputPlatform::MacI386) == 16,
                  "fractional zoom uses the original platform's search radius rounding");
            check(!snap_to_overlays(edge, grid, {10, 10}, 100, zoom, {true, false}, StylosInputPlatform::Win32) &&
                      snap_to_overlays(edge, grid, {10, 10}, 100, zoom, {true, false}, StylosInputPlatform::MacI386) ==
                          SnapResult{{10, 25}, false, true},
                  "the extra Mac search pixel reaches the guide beyond the strict Windows boundary");
        }
        check(!snap_to_overlays(guide, grid, {15, 50}, 100, 1, {}), "unrequested overlays do not snap");
        auto result = snap_to_overlays(guide, grid, {15, 50}, 100, 1, {true, false});
        check(result == SnapResult{{10, 50}, true, false}, "single-axis Guide snap preserves the other input axis");
        guide.enabled = false;
        check(!snap_to_overlays(guide, grid, {15, 50}, 100, 1, {true, false}),
              "shared Guide gate suppresses effective requests");
        guide.enabled = true;
        guide.records = {line(16)};
        check(!snap_to_overlays(guide, grid, {0, 50}, 100, 1, {true, false}),
              "Guide at exact radius is excluded by the collector's strict pixel boundary");
        guide.records = {line(15.6)};
        check(!snap_to_overlays(guide, grid, {0, 50}, 100, 1, {true, false}),
              "rounded boundary rejection precedes truncated candidate distance");
        guide.records = {line(15.4)};
        check(snap_to_overlays(guide, grid, {0, 50}, 100, 1, {true, false}) == SnapResult{{15, 50}, true, false},
              "admitted Guide uses separate continuous inches-to-pixels truncation");
        guide.records = {line(10), line(20)};
        check(snap_to_overlays(guide, grid, {15, 50}, 100, 1, {true, false})->point.x == 10,
              "Guide equal-distance tie keeps the earliest record");
        guide.records = {line(20), line(10), line(30, 0)};
        guide.records[0].marker = 1;
        check(snap_to_overlays(guide, grid, {15, 35}, 100, 1, {true, false}) == SnapResult{{20, 30}, true, true},
              "axes choose independently and active marker does not suppress candidates");
        grid.enabled = true;
        grid.spacing = {20, 0, 100};
        grid.subdivisions = 1;
        guide.records = {line(10)};
        check(snap_to_overlays(guide, grid, {15, 7}, 100, 1, {true, true}) == SnapResult{{10, 0}, true, true},
              "Guide wins a same-axis tie against later Grid while Y comes from Grid");
        check(snap_to_overlays(guide, grid, {15, 7}, 100, 1, {false, true}) == SnapResult{{20, 0}, true, true},
              "hiding Guide from effective settings allows Grid to win without changing stored requests");
        grid.spacing = {32, 0, 100};
        grid.position = {Length{16, 0, 100}, Length{16, 0, 100}};
        check(snap_to_overlays(guide, grid, {0, 0}, 100, 1, {false, true}) == SnapResult{{-16, -16}, true, true},
              "Grid includes exact-radius candidates and canonical earlier index wins a tie");
        grid.spacing = {20, 0, 100};
        grid.position = {Length{10, 0, 100}, Length{-10, 0, 100}};
        check(snap_to_overlays(guide, grid, {8, -8}, 100, 1, {false, true}) == SnapResult{{10, -10}, true, true},
              "positive and negative typed origins retain native phase normalization");
        grid.position = {Length{40, 0, 100}, Length{40, 0, 100}};
        check(
            snap_to_overlays(guide, grid, {20, 20}, 100, 1, {false, true}) == SnapResult{{19, 19}, true, true},
            "positive integral quotient is incremented before phase subtraction, retaining native last-bit truncation");
        grid.position = {Length{0, 0, 100}, Length{0, 0, 100}};
        grid.spacing = {1, 0, 100};
        grid.subdivisions = 16;
        const auto original = grid;
        const auto layout = grid_layout(grid, 1);
        check(layout.subdivisions == 8 &&
                  snap_to_overlays(guide, grid, {5, 7}, 100, 1, {false, true}) == SnapResult{{5, 7}, true, true} &&
                  grid == original,
              "density reduction halves subdivisions before generating snap candidates without mutating Grid");
        guide.records = {line(10)};
        check(snap_to_overlays(guide, grid, {25, 0}, 200, 1, {true, false})->point.x == 20,
              "candidate geometry converts at actual document DPI, independently of support DPI");
        guide.records = {{{.01, 4, 100}, 1, 0}};
        check(snap_to_overlays(guide, grid, {0, 40}, 100, 1, {true, false}) == SnapResult{{6, 40}, true, false},
              "unit4 Guide prefilters at zero pixels but contributes value times six inches to the reducer");
        grid.spacing = {.06, 3, 100};
        grid.subdivisions = 1;
        check(snap_to_overlays(guide, grid, {6, 6}, 100, 1, {false, true}) == SnapResult{{6, 6}, true, true},
              "inch typed Grid spacing avoids a millimeter detour that truncates this vector to five pixels");
        grid.spacing = {.01, 4, 100};
        grid.subdivisions = 8;
        const auto unit4 = grid_layout(grid, 1);
        check(
            unit4.subdivisions == 1 && unit4.spacing_mm == 3.048 &&
                snap_to_overlays(guide, grid, {12, 12}, 100, 1, {false, true}) == SnapResult{{12, 12}, true, true},
            "unit4 zero-pixel density reduces divisions then doubles and normalizes spacing to millimeters before snapping");
        grid.enabled = false;
        check(!snap_to_overlays(guide, grid, {15, 7}, 100, 1, {false, true}),
              "disabled Grid produces no candidate or result");
        bool rejected = false;
        try {
            snap_to_overlays(guide, grid, {std::numeric_limits<int>::max(), 0}, 100, 1, {true, false});
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "overflowing search bounds reject unsafe runtime input");
        std::cout << "PASS " << checks << " snap contracts\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << "\n";
        return 1;
    }
}
