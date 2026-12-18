#include "scatter.hpp"
#include "plot.hpp"
#include "retas/brush/csp_path.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace retas::brush::plot {
namespace {
using csp504::random_fraction;
struct HSV {
    double h, s, v;
};
HSV coordinates(Pixel p) {
    const double r = p.r, g = p.g, b = p.b;
    const double high = std::max({r, g, b}), range = high - std::min({r, g, b});
    if (!range)
        return {0, 0, high / 65535};
    double hue = high == r ? (g - b) / range : high == g ? 2 + (b - r) / range : 4 + (r - g) / range;
    return {(hue < 0 ? hue + 6 : hue) / 6, range / high, high / 65535};
}
Pixel vary(Pixel original, HSV p, HSV delta) {
    constexpr int scale = 16777215;
    auto component = [](double value) {
        if (!std::isfinite(value))
            throw std::invalid_argument("Invalid brush colour");
        return int(std::clamp(value, -1., 1.) * scale + std::copysign(.50000001, value));
    };
    auto h = component(p.h) + component(std::fmod(delta.h, 1.));
    if (h > scale)
        h -= scale;
    if (h < 0)
        h += scale;
    auto s = component(p.s);
    if (s)
        s = std::clamp(s + component(delta.s), 0, scale);
    const auto v = std::clamp(component(p.v) + component(delta.v), 0, scale);
    const auto angle = h == scale ? 0. : 6. * h / scale;
    const auto index = int(angle);
    const auto f = angle - index, value = double(v) / scale, sat = double(s) / scale;
    auto sample = [](double x) { return std::uint16_t(std::uint32_t(x * 4294967295. + .50000001) >> 16); };
    auto a = sample(value), b = sample(value * (1 - sat)), c = sample(value * (1 - sat * f)),
         d = sample(value * (1 - sat * (1 - f)));
    const Pixel colors[] = {{a, d, b, original.a},
                            {c, a, b, original.a},
                            {b, a, d, original.a},
                            {b, c, a, original.a},
                            {d, b, a, original.a},
                            {a, b, c, original.a}};
    return colors[index];
}
void transform(const MixSpace& space, int target, Pixel& primary, Pixel& secondary, HSV adjustment, double mix) {
    if (std::abs(adjustment.h) > 1e-8 || std::abs(adjustment.s) > 1e-8 || std::abs(adjustment.v) > 1e-8) {
        if (target != 2)
            primary = vary(primary, coordinates(primary), adjustment);
        if (target != 1)
            secondary = vary(secondary, coordinates(secondary), adjustment);
    }
    if (mix > 1e-8) {
        const auto n = unsigned(std::clamp(mix, 0., 1.) * one + .50000001);
        auto alpha = primary.a;
        primary = space.blend(primary, secondary, one - n, n);
        primary.a = alpha;
    }
}
} // namespace
Colors::Colors(const Stroke& stroke, std::uint32_t& seed)
    : s_(*stroke.style), space_(s_), main_(stroke.color), secondary_(stroke.secondary) {
    if (!s_.vary_stroke)
        return;
    auto signed_unit = [&](double v) { return v * (random_fraction(seed) * 2 - 1); };
    const HSV delta{
        signed_unit(s_.stroke_hue / 360), signed_unit(s_.stroke_saturation), signed_unit(s_.stroke_value)};
    auto ratio = random_fraction(seed) * s_.stroke_secondary;
    transform(space_, s_.color_target, main_, secondary_, delta, ratio);
}
Pixel Colors::dab(
    const Sample& q, double speed, const Taper* taper, double envelope, std::uint32_t& seed, Pixel* accent) const {
    if (accent)
        *accent = secondary_;
    if (!s_.vary_color)
        return main_;
    const double altitude =
        std::round(std::clamp(90 - std::max(std::abs(q.tilt_x), std::abs(q.tilt_y)), 0., 90.)) / 90;
    const auto a = coordinates(main_), b = coordinates(secondary_);
    auto driven = [&](Channel channel, double v, double x = 0, double y = 0) {
        const auto& d = s_.control(channel);
        auto result = d.apply(v, q.pressure, altitude, speed, seed, false);
        if (taper)
            result *= taper->effect(channel, envelope);
        if (!(d.flags & 128))
            return result;
        auto u = random_fraction(seed);
        if (channel == Channel::Hue || channel == Channel::Secondary)
            return result * (d.random_min + (1 - d.random_min) * u);
        auto low = s_.color_target == 0 ? -std::max(x, y) : s_.color_target == 2 ? -y : -x;
        auto high = s_.color_target == 0 ? 1 - std::min(x, y) : s_.color_target == 2 ? 1 - y : 1 - x;
        const auto edge = d.random_min * result;
        return std::lerp(std::max(low, std::min(edge, result)), std::min(high, std::max(edge, result)), u);
    };
    auto secondary = driven(Channel::Secondary, s_.secondary);
    HSV delta{driven(Channel::Hue, s_.hue / 360),
              driven(Channel::Saturation, s_.saturation, a.s, b.s),
              driven(Channel::Value, s_.value, a.v, b.v)};
    auto first = main_, second = secondary_;
    transform(space_, s_.color_target, first, second, delta, secondary);
    if (accent)
        *accent = second;
    return first;
}
static Rotation interpolate_rotation(double degrees) {
    if (!std::isfinite(degrees))
        throw std::invalid_argument("Invalid spray orientation");
    const auto first = std::floor(degrees);
    auto a = rotation(first), b = rotation(first + 1);
    return {std::lerp(a.c, b.c, degrees - first), std::lerp(a.s, b.s, degrees - first)};
}
Point particle_offset(const Style& s, std::size_t i, double degrees, double radius, std::uint32_t& seed) {
    if (s.fixed_particles) {
        auto p = s.points.at(i);
        auto rot = interpolate_rotation(degrees);
        return {radius * (p.x * rot.c - p.y * rot.s), radius * (p.x * rot.s + p.y * rot.c)};
    }
    double distance = 1;
    if (s.bias > -1) {
        const auto u = random_fraction(seed), v = random_fraction(seed), b = s.bias;
        if (b <= 0)
            distance = (1 + b) * std::max(u, v) - b;
        else {
            auto a = 1 - b;
            distance = u <= a ? (a * u > v ? u : a * v) : ((1 - u) / b > v ? u : 1 - b * v);
        }
    }
    const auto rot = interpolate_rotation(360 * random_fraction(seed));
    return {radius * distance * rot.c, radius * distance * rot.s};
}
} // namespace retas::brush::plot
