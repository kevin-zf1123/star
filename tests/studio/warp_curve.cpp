#include "../../src/tools/vector/warp_curve.hpp"
#include "support.hpp"
#include "retas/vector_render.hpp"
#include <cmath>
#include <chrono>
#include <numeric>
#include <iostream>
#include <iomanip>
#include <vector>
#include <algorithm>
using namespace retas;
using namespace retas::studio;
using namespace retas::drawing_edit;
namespace {
using P = VectorPoint;
P input_curve(double w, double h, double t, bool line) {
    // Source samples for the oracle are evaluated in Bernstein form, not
    // from the fitter's subdivision cache or its error probes.
    double u = 1 - t;
    return {w * (.125 * u * u + u * t + .875 * t * t), h * (.5 * u * u + (line ? 1. : .125) * u * t + .5 * t * t)};
}
double error(P a, P b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}
P scaled(P v, double s) {
    return {v.x * s, v.y * s};
}
void repeated_push(bool live) {
    // A short bend whose legs nearly oppose each other in the 1/16 pixel grid.
    VectorLineSpan source{};
    source.start = {3201, 3207};
    source.control = {3200, 3209};
    source.end = {3200, 3205};
    source.fixed_width = true;
    source.half_width = 16;
    std::vector<VectorLineSpan> spans{source};
    ProcessSettings cfg;
    cfg.output = Output::Push;
    cfg.strength = 26;
    cfg.diameter = 350;
    cfg.hardness = 0;
    cfg.pressure = false;
    for (int round = 0; round < 12; ++round) {
        std::vector<WarpedCurve> curves;
        for (const auto& span : spans)
            curves.emplace_back(span);
        ToolPoint prior{200, 200};
        std::vector<Deformation> stamps;
        for (int i = 1; i <= 8; ++i) {
            ToolPoint next{200. + i * 3., 200. + i * .5};
            for (const auto& stamp : deformation_steps(cfg, prior, next, false, {0, 0, 512, 512})) {
                stamps.push_back(stamp.local(0, 0, 16));
                for (auto& curve : curves)
                    curve.advance(stamps.back());
            }
            prior = next;
            if (i != 8 && (!live || i % 2))
                continue;
            spans.clear();
            for (auto& curve : curves)
                for (const auto& arc : curve.fit()) {
                    for (int j = 0; j <= 32; ++j) {
                        double t = std::lerp(arc.first, arc.last, j / 32.);
                        auto p = evaluate_span(curve.original(), t);
                        for (const auto& step : stamps)
                            p = step.push(p);
                        require(error(p, arc.at(t)) <= 1., "a repeated push exceeded one native grid unit");
                    }
                    if (arc.a == arc.b)
                        continue;
                    auto span = source;
                    span.start = arc.a;
                    span.control = arc.c;
                    span.end = arc.b;
                    span.linear = arc.linear;
                    spans.push_back(span);
                }
            require(!spans.empty(), "a repeated push erased the bend");
            VectorLineGeometry geometry;
            geometry.strokes.push_back({1, 0xffff000000000000ULL, spans});
            require(can_render_vector_line_geometry(geometry, {512, 512}),
                    "repeated push produced a curve that cannot be rendered");
        }
    }
}
struct Result {
    std::size_t pieces{}, probes{};
    double peak{}, rms{}, ms{}, position{};
};
Result run(int w, int h, int tip, Output mode, bool line, bool live, int grid, unsigned detail) {
    auto first = scaled(input_curve(w, h, 0, line), 16), last = scaled(input_curve(w, h, 1, line), 16);
    VectorLineSpan source{};
    source.start = first;
    source.end = last;
    source.control = {8. * w, (line ? 8. : 1.) * h};
    source.linear = line;
    source.half_width = 12;
    source.fixed_width = true;
    auto center = input_curve(w, h, .3713, line);
    ProcessSettings s;
    s.output = mode;
    s.strength = 80;
    s.diameter = tip;
    s.hardness = 55;
    std::vector<Deformation> stamps;
    WarpedCurve curve(source);
    auto start = std::chrono::steady_clock::now();
    ToolPoint prior{center.x - .1 * tip, center.y - .17 * tip};
    for (int i = 0; i <= 8; ++i) {
        ToolPoint next{center.x + tip * (.025 * i - .1), center.y + tip * (.0425 * i - .17)};
        auto steps = deformation_steps(s, prior, next, !i, {0, 0, w, h});
        for (auto& step : steps) {
            stamps.push_back(step);
            curve.advance(step.local(0, 0, 16));
        }
        if (live)
            curve.fit(detail);
        prior = next;
    }
    auto& arcs = curve.fit(detail);
    Result r{arcs.size(), curve.probes()};
    r.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    require(!arcs.empty() && arcs.front().first == 0 && arcs.back().last == 1, "extent of warped stroke");
    for (std::size_t i = 1; i < arcs.size(); ++i)
        require(arcs[i].a == arcs[i - 1].b && arcs[i].first == arcs[i - 1].last, "seam on a subdivision");
    std::size_t index = 0;
    for (int j = 0; j <= grid; ++j) {
        double t = double(j) / grid;
        if (j == 0)
            t = 0;
        while (index + 1 < arcs.size() && t > arcs[index].last)
            ++index;
        auto q = input_curve(w, h, t, line);
        for (auto& step : stamps)
            q = step.push(q);
        auto approx = scaled(arcs[index].at(t), 1. / 16);
        auto delta = error(q, approx);
        if (delta > r.peak) {
            r.peak = delta;
            r.position = t;
        }
        r.rms += delta * delta;
        for (auto it = stamps.rbegin(); it != stamps.rend(); ++it)
            q = it->pull(q);
        auto p = input_curve(w, h, t, line);
        require(std::round(q.x * 16) == std::round(p.x * 16) || std::abs(q.x - p.x) * 16 < .5,
                "inverse mapping changed encoded x");
        require(std::round(q.y * 16) == std::round(p.y * 16) || std::abs(q.y - p.y) * 16 < .5,
                "inverse mapping changed encoded y");
    }
    r.rms = std::sqrt(r.rms / (grid + 1));
    require(curve.changed() && r.pieces > 1, "stamp missed the middle of a long native curve");
    require(r.peak <= detail / 16., "native curves exceeded requested accuracy");
    return r;
}
}  // namespace
int main(int argc, char**) try {
    repeated_push(true);
    repeated_push(false);
    bool full = argc > 1;
    std::cout << std::fixed << std::setprecision(6);
    std::cout << "width,height,tip,mode,straight,live,grid_unit,parts,probes,peak_px,rms_px,fit_ms,peak_parameter\n";
    for (auto [w, h] : {std::pair{1280, 720}, std::pair{1920, 1080}, std::pair{2520, 1680}, std::pair{3840, 2160}})
        for (auto tip : {8, 32, 96, 256, 512})
            for (unsigned mode = 0; mode < 7; ++mode)
                for (bool straight : {true, false})
                    for (bool live : {true, false})
                        for (unsigned detail : {1u, 2u, 4u}) {
                            if (!full && (w != 1920 || detail != 1 || (!live && mode) || (tip != 8 && tip != 96)))
                                continue;
                            auto r = run(w, h, tip, Output(unsigned(Output::Push) + mode), straight, live,
                                         full ? 16384 : 4096, detail);
                            std::cout << w << ',' << h << ',' << tip << ',' << mode << ',' << straight << ',' << live
                                      << ',' << detail << ',' << r.pieces << ',' << r.probes << ',' << r.peak << ','
                                      << r.rms << ',' << r.ms << ',' << r.position << '\n';
                        }
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << std::endl;
    return 1;
}
