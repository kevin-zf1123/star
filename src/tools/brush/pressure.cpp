#include "retas/brush/pressure.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace retas::brush {
namespace {
constexpr double grid = PressureCurve::grid;
double nearest(double n) {
    return std::trunc(n + std::copysign(.50000001, n));
}
}  // namespace
PressureCurve::PressureCurve() : PressureCurve(Graph{{{0, 0}, {1, 1}}}) {
}
PressureCurve::PressureCurve(Graph g) : response(std::move(g)) {
    const auto& pts = response.points;
    if (pts.size() < 2 || pts.front().x != 0 || pts.back().x != 1)
        throw std::invalid_argument("pressure.invalid");
    for (auto p : pts)
        if (!(p.x >= 0 && p.x <= 1 && std::isfinite(p.y)))
            throw std::invalid_argument("pressure.invalid");
    for (std::size_t n = 0; n < lut.size(); ++n) {
        const double v = response.value(double(n) / grid);
        if (!std::isfinite(v))
            throw std::invalid_argument("pressure.invalid");
        lut[n] = float(std::clamp(v, 0., 1.));
    }
}
float PressureCurve::map(float p) const noexcept {
    if (!(p > 0))
        return lut.front();
    if (p >= 1)
        return lut.back();
    const float x = p * grid;
    const auto i = std::size_t(x);
    return std::lerp(lut[i], lut[i + 1], x - float(i));
}
bool PressureCapture::add(std::span<const double> samples, bool accumulate) {
    if (samples.size() < 2)
        return false;
    std::vector<double> sorted(samples.begin(), samples.end());
    for (double sample : sorted)
        if (!(sample >= 0 && sample <= 1))
            throw std::invalid_argument("pressure.invalid");
    std::ranges::sort(sorted);
    if (sorted.front() == sorted.back())
        return false;
    if (!accumulate)
        *this = {};
    minima += sorted.front();
    maxima += sorted.back();
    ++count;
    std::size_t used = 0;
    for (unsigned i = 0; i < sums.size(); ++i) {
        const auto a = std::size_t(nearest(double(sorted.size()) * i / sums.size()));
        const auto b = std::size_t(nearest(double(sorted.size()) * (i + 1) / sums.size()));
        if (a == b)
            continue;
        auto& pair = sums[used++];
        pair.x += (i + .5) / sums.size();
        pair.y += std::accumulate(sorted.begin() + a, sorted.begin() + b, 0.) / double(b - a);
    }
    buckets = std::max(buckets, used);
    return true;
}
Graph PressureCapture::fit() const {
    if (!count || !(maxima > minima))
        return {{{0, 0}, {1, 1}}};
    Graph out;
    auto& p = out.points;
    const double peak = maxima / count;
    p.push_back({0, 0});
    for (std::size_t i = 0; i < buckets; ++i) {
        // The collector checks the preceding output before appending the next.
        p.back().y = std::min(grid, p.back().y);
        p.push_back({nearest(std::min(grid, grid * sums[i].x / count)),
                     nearest(grid * (sums[i].y - minima) / (maxima - minima))});
    }
    p.push_back({grid, grid});
    std::ranges::reverse(p);
    for (auto& pt : p)
        pt = {grid - pt.x, grid - pt.y};
    if (peak < 1 && p.size() >= 2 && p.size() <= 13) {
        auto end = p.back();
        for (std::size_t i = 1; i < p.size(); ++i)
            p[i].x = nearest(p[i].x * std::max(peak, .1));
        p.push_back(p.back());
        p.push_back(end);
    }
    for (auto& pt : p)
        pt = {pt.x / grid, pt.y / grid};
    return out;
}
Graph adjust_pressure(Graph g, bool softer) {
    auto& p = g.points;
    if (p.size() == 2) {
        auto a = p.front(), b = p.back();
        p.clear();
        for (double f : {0., .25, .5, .75, 1.})
            p.push_back({std::lerp(a.x, b.x, f), std::lerp(a.y, b.y, f)});
    }
    for (auto& pt : p) {
        const double y = std::clamp(pt.y, 0., 1.);
        pt.y = std::clamp(softer ? std::sqrt(4 * y + 2.25) - 1.5 : .75 * y + .25 * y * y, 0., 1.);
    }
    return g;
}
}  // namespace retas::brush
