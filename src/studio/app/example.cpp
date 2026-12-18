#include "app.hpp"
#include <array>
#include <cmath>
#include <numbers>
namespace retas::studio {
// Small generated vector cut for exploring the workspace without user files.
Project example_cut() {
    CutSpec spec;
    spec.name = "Example";
    spec.width = 960;
    spec.height = 540;
    spec.drawings = 7;
    spec.frames = 7;
    spec.hold = 1;
    auto p = Project::create_cut(spec);
    for (int i = 0; i < 7; ++i) {
        p.activate(p.drawings()[i].id);
        StylosPenSettings pen;
        pen.sampling = false;
        pen.width_px = 3;
        const double phase = (i - 3) * .38, ox = 482 + 90 * (i - 3), oy = 241 + 115 * phase * phase;
        const auto pt = [&](double x, double y) {
            const auto a = .27 * phase;
            return ContinuousViewPoint{ox + .75 * (x * std::cos(a) - y * std::sin(a)),
                                       oy + .75 * (x * std::sin(a) + y * std::cos(a))};
        };
        auto curve = [&](std::initializer_list<Point> knots, std::uint64_t color = 0xffff37372b2b2424ull) {
            std::vector<VectorBrushStrokeSample> samples;
            auto it = knots.begin();
            auto a = *it++;
            samples.push_back({pt(a.x, a.y), pen.pressure ? .45 : 1.});
            while (it != knots.end()) {
                const auto c = *it++, z = *it++;
                for (int n = 1; n <= 12; ++n) {
                    const double t = n / 12., u = 1 - t;
                    samples.push_back({pt(u * u * a.x + 2 * u * t * c.x + t * t * z.x,
                                          u * u * a.y + 2 * u * t * c.y + t * t * z.y),
                                       pen.pressure ? .45 + .55 * std::sin(t * std::numbers::pi) : 1.});
                }
                a = z;
            }
            p.stroke(p.key(p.active_id()), pen, color, samples);
        };
        pen.pressure = true;
        curve({{-132, 3},
               {-150, -38},
               {-189, -42},
               {-251, -50},
               {-238, 3},
               {-226, 32},
               {-205, 7},
               {-193, -10},
               {-214, -16},
               {-219, -19},
               {-218, -8}});
        pen.pressure = false;
        curve({{-127, 24}, {-164, -19}, {-188, -24}, {-213, -30}, {-219, -12}});
        curve({{-118, 8},   {-80, -53}, {40, -54},   {58, -139},  {68, -135}, {89, -114}, {101, -95},
               {124, -103}, {146, -87}, {178, -120}, {185, -113}, {185, -66}, {179, -48}, {212, -9},
               {171, 17},   {161, 23},  {136, 24},   {225, 31},   {213, 51},  {206, 65},  {157, 59},
               {100, 60},   {69, 58},   {25, 80},    {-61, 67},   {-100, 66}, {-135, 98}, {-173, 108},
               {-173, 90},  {-173, 82}, {-131, 54},  {-139, 26},  {-118, 8}});
        curve({{-132, 49}, {-76, 5}, {-68, 40}});
        curve({{107, 22}, {103, 53}, {68, 58}});
        curve({{129, -18}, {136, -5}, {145, -17}, {151, -6}, {160, -18}});
        curve({{99, -10}, {81, -12}, {68, -15}});
        curve({{99, -2}, {83, 2}, {65, 7}});
        curve({{184, -10}, {201, -15}, {222, -17}});
        curve({{182, -2}, {202, -1}, {220, 5}});
        curve({{73, -92}, {76, -85}, {79, -76}});
        curve({{166, -78}, {170, -84}, {175, -85}});
        pen.width_px = 7;
        curve({{121, -44}, {121, -39}, {121, -34}});
        curve({{164, -44}, {164, -39}, {164, -34}});
        pen.width_px = 4;
        curve({{139, -22}, {145, -18}, {150, -22}});
        pen.width_px = 3;
        for (int j = 0; j < 3; ++j) {
            double x = -23 + 19 * j;
            curve({{x, -50}, {x + 6, -35}, {x + 8, -24}});
        }
        curve({{-100, 110}, {-20, 112}, {86, 106}}, 0xffffcdcd87875656ull);
        for (int k = 0; k < 3; ++k) {
            double x = -236 + k * 20, y = 53 - k * 16;
            curve({{x, y}, {x + 20, y - 2}, {x + 36, y - 3}}, 0xffffcdcd87875656ull);
        }
        // Start the demo with a clean independent per-drawing history.
        auto data = p.active().document->data;
        *p.active().document = Document(std::move(data));
    }
    p.seek(ScoreBank::Derived, 0, 3);
    return p;
}
} // namespace retas::studio
