#include "support.hpp"
#include "retas/brush/csp_path.hpp"
#include "retas/brush/dga.hpp"
#include <iostream>
#include <bit>
#include <cmath>
#include <limits>

using namespace retas::brush::csp504;
namespace {
void inspect_dga() {
    using namespace retas::brush;
    std::array<NativeStroke, 2> strokes{};
    require(!nearest_span(strokes, {2, 3}), "empty plane has no selection");
    NativeSpan arch;
    arch.x1 = 96;
    arch.control_x = 48;
    arch.control_y = 96;
    strokes[1].spans.push_back(arch);
    auto hit = nearest_span(strokes, {48, 48});
    require(hit && hit->stroke == 1 && hit->parameter == .5 && point_on_span(arch, hit->parameter) == Point{48, 48},
            "pick the curve center, not the control polygon");
    // A returning quadratic visits x = 36 twice. The two interior minima
    // are separated by a maximum at t = 1/2.
    auto returning = arch;
    returning.control_x = 96;
    returning.x1 = returning.control_y = 0;
    strokes[0].spans.push_back(returning);
    hit = nearest_span(strokes, {36, 0});
    require(hit && hit->stroke == 0 && point_on_span(returning, hit->parameter) == Point{36, 0},
            "pick a returning span");
    auto straight = arch;
    straight.linear = true;
    strokes[1].spans.push_back(straight);
    hit = nearest_span(strokes, {72, -400000});
    require(hit && hit->stroke == 1 && hit->span == 1 && hit->parameter == .75 &&
                point_on_span(straight, hit->parameter) == Point{72, 0},
            "linear flag ignores the saved control, including far clicks");
    hit = nearest_span(strokes, {-1, -1});
    require(hit && hit->stroke == 0 && hit->parameter == 0, "stable ties at a shared endpoint");
    strokes[0].spans = {NativeSpan{}};
    hit = nearest_span(strokes, {0, 0});
    require(hit && hit->stroke == 0 && hit->parameter == 0, "degenerate segment");
    refused([&] { nearest_span(strokes, {0, NAN}); }, "nonfinite pointer");
    refused([&] { point_on_span(straight, 2); }, "invalid width parameter");
}
} // namespace
int main() {
    try {
        inspect_dga();
        Curve chord = Line{{0, 0}, {3, 4}};
        require(length(chord) == 5 && fast_segments(chord) == 1, "straight length");
        require(at_distance(chord, 5, 2.5).position == Point{1.5, 2}, "straight inverse");
        Curve cubic = Cubic{{0, 0}, {2, 4}, {4, 4}, {6, 0}};
        require(evaluate(cubic, .5) == Point{3, 3}, "cubic Bernstein center");
        auto reduced = exact_centerline(cubic);
        require(reduced && reduced->size() == 1 && reduced->front() == GridCurve{{0, 0}, {48, 96}, {96, 0}, false},
                "exact degree reduction");
        require(!exact_centerline(Cubic{{0, 0}, {2, 4}, {4, 5}, {6, 0}}), "general cubic was silently flattened");
        require(!exact_centerline(Line{{0, 0}, {1. / 32, 2}}), "non-grid line rounded");
        require(!exact_centerline(Quadratic{{0, 0}, {1.25, 1. / 32}, {4, 5}}), "non-grid control rounded");
        const auto width = exact_half_width(3.125);
        require(width && *width == std::bit_cast<std::uint32_t>(25.f), "sixteenths of half-width");
        require(!exact_half_width(3.1) && !exact_half_width(-2), "lossy line width accepted");
        Curve even = Quadratic{{0, 0}, {64, 0}, {128, 0}};
        require(length(even) == 128 && length(even, LengthMode::HighPrecision) == 128, "two chord-count policies");
        require(at_distance(even, 128, 32).t == .25 && fast_segments(even) == 64,
                "curve inverse and outline subdivision");
        Curve broad = Quadratic{{0, 0}, {1024, 0}, {2048, 0}};
        require(fast_segments(broad) == 255, "normal outline sample count");
        require(limit_neighbor({0, 0}, {2, 0}, {100, 0}) == Point{10, 0}, "remote knot limiter minimum");
        require(limit_neighbor({0, 0}, {6, 0}, {100, 0}) == Point{15, 0}, "remote knot limiter ratio");

        // Midpoint basis after reduction by 99: 1/66, -10/99,
        // 58/99, 58/99, -10/99, 1/66. Use integer expected coordinates.
        const std::array<int, 6> result{3, -20, 116, 116, -20, 3};
        for (int i = 0; i < 6; ++i) {
            Spline s;
            s.neighbors[i].x = 198;
            require(evaluate(s, .5) == Point{double(result[i]), 0}, "six-knot spline basis");
        }
        Spline s;
        for (int i = 0; i < 6; ++i)
            s.neighbors[i] = {double((i - 2) * 99), 0};
        require(evaluate(s, 0) == Point{0, 0} && evaluate(s, 1) == Point{99, 0} &&
                    evaluate(s, .25) == Point{24.625, 0},
                "spline polynomial");
        auto halves = exact_centerline(s);
        require(halves && halves->size() == 2 && halves->front() == GridCurve{{0, 0}, {392, 0}, {792, 0}, false} &&
                    halves->back() == GridCurve{{792, 0}, {1192, 0}, {1584, 0}, false},
                "exact spline split into two quadratic controls");
        s.neighbors[0].y = .0625;
        require(!exact_centerline(s), "non-grid spline silently fitted");
        require(covered(128, 1) && !covered(127, 1) && covered(32768, 2) && !covered(32767, 2) &&
                    covered(0x80000000u, 4) && !covered(0x7fffffffu, 4),
                "mask depth tests the high bit");
        auto boundaries = mask_boundaries(Line{{0, 0}, {8, 0}}, 8, [](Point p) { return p.x >= 2 && p.x < 6; });
        require(boundaries == std::vector<Boundary>{{.25, true}, {.75, false}}, "mask entry and exit");
        require(stylos_eraser_type(EraseMode::ToIntersection) == 2 && stylos_eraser_type(EraseMode::Whole) == 1,
                "map erasure by semantics");
        std::uint32_t seed = 0;
        require(random_fraction(seed) == 18. / 32768 && seed == 1234567u &&
                    random_fraction(seed) == 30943. / 32768 && seed == 4175384578u,
                "dab stream advances before sampling");
        std::stop_source stop;
        stop.request_stop();
        refused([&] { length(even, LengthMode::HighPrecision, stop.get_token()); }, "cancelled path evaluation");
        refused([&] { evaluate(cubic, std::numeric_limits<double>::quiet_NaN()); }, "nonfinite parameter");
        std::cout << "CSP 5.0.4 path, mask, random state and exact grid cases passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
