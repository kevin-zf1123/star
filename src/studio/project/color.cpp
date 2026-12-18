#include "retas/studio/color.hpp"
#include "../../canvas/lab_lightness.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace retas::studio {
std::span<const Channel> channels(ColorModel m) {
    static constexpr Channel hsv[] = {{'H', 0, 360}, {'S', 0, 100}, {'V', 0, 100}};
    static constexpr Channel hsl[] = {{'H', 0, 360}, {'S', 0, 100}, {'L', 0, 100}};
    static constexpr Channel lab[] = {{'L', 0, 100}, {'a', -128, 127}, {'b', -128, 127}};
    static constexpr Channel cmyk[] = {{'C', 0, 100}, {'M', 0, 100}, {'Y', 0, 100}, {'K', 0, 100}};
    static constexpr Channel rgb[] = {{'R', 0, 255}, {'G', 0, 255}, {'B', 0, 255}};
    switch (m) {
    case ColorModel::HSV:
        return hsv;
    case ColorModel::HSL:
        return hsl;
    case ColorModel::Lab:
        return lab;
    case ColorModel::CMYK:
        return cmyk;
    case ColorModel::RGB:
        return rgb;
    }
    throw std::invalid_argument("Unknown color model");
}
namespace {
constexpr double white_x = .9642956764295678, white_z = .8251046025104604;
namespace lab = canvas::lab_d50;
double gamma(double c) {
    return c <= .0031308 ? 12.92 * c : 1.055 * std::pow(c, 1. / 2.4) - .055;
}
double inv_f(double c) {
    const auto v = c * c * c;
    return v > lab::epsilon ? v : (116 * c - 16) / lab::kappa;
}
unsigned rgb_bytes(double r, double g, double b, bool* clipped) {
    auto byte = [clipped](double x) {
        const double n = std::round(x * 255);
        if (clipped && (n < 0 || n > 255))
            *clipped = true;
        return unsigned(std::clamp(n, 0., 255.));
    };
    return (byte(r) << 16) | (byte(g) << 8) | byte(b);
}
} // namespace
Channels color_coordinates(ColorModel model, unsigned rgb, double last) {
    double r = ((rgb >> 16) & 255) / 255., g = ((rgb >> 8) & 255) / 255., b = (rgb & 255) / 255.;
    if (model == ColorModel::RGB)
        return {r * 255, g * 255, b * 255};
    const auto hi = std::max({r, g, b}), lo = std::min({r, g, b}), d = hi - lo;
    if (model == ColorModel::Lab) {
        const auto& linear=lab::linear_bytes();
        r=linear[(rgb>>16)&255];
        g=linear[(rgb>>8)&255];
        b=linear[rgb&255];
        const double x = lab::f((.4360657468742695 * r + .3851515095901597 * g + .1430784199651387 * b) / white_x);
        const double y = lab::f(lab::y(r,g,b));
        const double z = lab::f((.0139239214631694 * r + .0970813242314102 * g + .7140993568158808 * b) / white_z);
        return {116 * y - 16, 500 * (x - y), 200 * (y - z)};
    }
    if (model == ColorModel::CMYK) {
        if (hi == 0)
            return {0, 0, 0, 100};
        return {(1 - r / hi) * 100, (1 - g / hi) * 100, (1 - b / hi) * 100, (1 - hi) * 100};
    }
    double hue = last;
    if (d != 0) {
        hue = 60 * (r == hi ? (g - b) / d : g == hi ? 2 + (b - r) / d : 4 + (r - g) / d);
        if (hue < 0)
            hue += 360;
    }
    if (model == ColorModel::HSV)
        return {hue, hi ? 100 * d / hi : 0, 100 * hi};
    double l = (hi + lo) / 2;
    return {hue, d ? 100 * d / (1 - std::abs(2 * l - 1)) : 0, 100 * l};
}
unsigned color_rgb(ColorModel model, Channels v, bool* clipped) {
    if (clipped)
        *clipped = false;
    auto info = channels(model);
    for (std::size_t i = 0; i < info.size(); ++i) {
        if (!std::isfinite(v[i]))
            throw std::invalid_argument("Non-finite channel");
        v[i] = std::clamp(v[i], info[i].low, info[i].high);
    }
    if (model == ColorModel::RGB)
        return rgb_bytes(v[0] / 255, v[1] / 255, v[2] / 255, clipped);
    if (model == ColorModel::Lab) {
        const auto f = (v[0] + 16) / 116;
        auto x = white_x * inv_f(f + v[1] / 500), y = inv_f(f), z = white_z * inv_f(f - v[2] / 200);
        return rgb_bytes(gamma(3.1341358529001173 * x - 1.6173859980180425 * y - .4906622179110975 * z),
                         gamma(-.9787954765557781 * x + 1.9162543773959888 * y + .033442873390367 * z),
                         gamma(.0719553925579474 * x - .2289767598151821 * y + 1.405386035113118 * z),
                         clipped);
    }
    if (model == ColorModel::CMYK) {
        const auto k = 1 - v[3] / 100;
        return rgb_bytes((1 - v[0] / 100) * k, (1 - v[1] / 100) * k, (1 - v[2] / 100) * k, clipped);
    }
    const auto h = v[0] / 60, s = v[1] / 100, l = v[2] / 100;
    const auto chroma = (model == ColorModel::HSV ? l : 1 - std::abs(2 * l - 1)) * s;
    const auto minimum = l - (model == ColorModel::HSV ? chroma : chroma / 2);
    auto channel = [&](double n) {
        return minimum + chroma * std::clamp(std::abs(std::fmod(h + n, 6.) - 3) - 1, 0., 1.);
    };
    return rgb_bytes(channel(0), channel(4), channel(2), clipped);
}
} // namespace retas::studio
