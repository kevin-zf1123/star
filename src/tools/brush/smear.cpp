#include "mixing.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace retas::brush::plot {
namespace {
using Wide = std::uint64_t;
using Field = Smear::Field;
// The first six rows are the Q15 integrals for the small-radius filter.
// The outer taps of the two sampled kernels have zero weight.
constexpr std::array<std::array<unsigned, 6>, 6> kernel{{{32768},
                                                         {29622, 1573},
                                                         {19490, 6434, 205},
                                                         {13798, 7914, 1482, 89},
                                                         {10910, 7716, 2730, 483},
                                                         {8726, 6989, 3594, 1187, 251}}};
struct Sum {
    Wide mask{}, alpha{}, red{}, green{}, blue{};
    void step(Pixel c, Wide weight, bool add) {
        if (!weight)
            return;
        auto a = weight * c.a;
        if (add) {
            if (alpha > (std::numeric_limits<Wide>::max)() / 65535 - a)
                throw std::overflow_error("Smear accumulator");
            mask += weight;
            alpha += a;
            red += a * c.r;
            green += a * c.g;
            blue += a * c.b;
        } else {
            mask -= weight;
            alpha -= a;
            red -= a * c.r;
            green -= a * c.g;
            blue -= a * c.b;
        }
    }
    Pixel pixel() const {
        if (!alpha || !mask)
            return {};
        auto part = [&](Wide v) { return std::uint16_t(v / alpha + (v % alpha >= (alpha + 1) / 2)); };
        return {part(red), part(green), part(blue), std::uint16_t((alpha + mask / 2) / mask)};
    }
};
void pass(const Field& src, Field& dst, int radius, bool horizontal, bool weighted) {
    const int length = horizontal ? src.w : src.h, lines = horizontal ? src.h : src.w;
    const auto increment = horizontal ? 1 : src.w;
    const Wide norm = weighted ? 32768 : 2ull * radius + 1;
    for (int row = 0; row < lines; ++row) {
        Sum window;
        const auto start = horizontal ? std::size_t(row) * src.w : std::size_t(row);
        auto sample = [&](int pos, unsigned tap, bool add) {
            const auto id = start + std::size_t(pos) * increment;
            if (src.mask[id])
                window.step(src.colors[id], Wide(tap) * src.mask[id], add);
        };
        if (!weighted)
            for (int j = 0; j < std::min(radius, length); ++j)
                sample(j, 1, true);
        for (int i = 0; i < length; ++i) {
            if (weighted) {
                window = {};
                for (int j = std::max(0, i - radius); j <= std::min(length - 1, i + radius); ++j)
                    sample(j, kernel[radius][std::abs(j - i)], true);
            } else {
                if (i > radius)
                    sample(i - radius - 1, 1, false);
                if (i < length - radius)
                    sample(i + radius, 1, true);
            }
            const auto index = start + std::size_t(i) * increment;
            dst.colors[index] = window.pixel();
            dst.mask[index] = std::uint16_t((window.mask + norm / 2) / norm);
        }
    }
}
}  // namespace
void Smear::Field::resize(int width, int height) {
    w = width;
    h = height;
    colors.resize(std::size_t(width) * height);
    mask.resize(colors.size());
}
void Smear::filter(Field& area, int radius, bool quality) {
    if (radius <= 0)
        return;
    scratch.resize(area.w, area.h);
    auto run = [&](int r, bool weighted) {
        pass(area, scratch, r, true, weighted);
        pass(scratch, area, r, false, weighted);
    };
    if (!quality || radius <= 5) {
        run(radius, quality);
        return;
    }
    const double sigma = radius / 3.32904297;
    const int t = int(std::sqrt(4 * sigma * sigma + 1)), even = t + (t & 1);
    const double l = even - 1;
    const auto narrow = std::lround((3 * l * l + 12 * l + 9 - 12 * sigma * sigma) / (4 * (l + 1)));
    for (int i = 0; i < 3; ++i)
        run(even / 2 - int(i < narrow), false);
}
}  // namespace retas::brush::plot
