#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace retas::canvas::lab_d50 {
// The Y row of linear sRGB -> XYZ with Bradford adaptation to D50.
// Y is relative to the white point. Only this row is needed for L*.
inline constexpr std::array<double, 3> y_weights{.2224931771105653, .7168870130944824, .0606198097949524};
inline constexpr double epsilon = 216. / 24389., kappa = 24389. / 27.;
inline double decode(double c) noexcept {
    return c <= .04045 ? c / 12.92 : std::pow((c + .055) / 1.055, 2.4);
}
inline double f(double t) noexcept {
    return t > epsilon ? std::cbrt(t) : (kappa * t + 16.) / 116.;
}
inline double y(double r, double g, double b) noexcept {
    return y_weights[0] * r + y_weights[1] * g + y_weights[2] * b;
}
inline double lightness(double relative_y) noexcept {
    // Normalized L*. Clamp the white endpoint after the matrix product.
    if (relative_y >= 1.)
        return 1.;
    return relative_y <= epsilon ? (kappa / 100.) * relative_y : 1.16 * std::cbrt(relative_y) - .16;
}
inline const std::array<double, 256>& linear_bytes() noexcept {
    static const auto table = [] {
        std::array<double, 256> values{};
        for (unsigned i = 0; i < values.size(); ++i)
            values[i] = decode(i / 255.);
        return values;
    }();
    return table;
}
inline double linear_sample(float c) noexcept {
    if (!(c > 0.f))
        return 0.;
    if (c >= 1.f)
        return 1.;
    const auto i = unsigned(c * 255.f + .5f);
    // The common opaque case is an exact byte. Partial coverage can
    // produce any ratio, so do not quantize it to the nearest byte.
    return c == i / 255.f ? linear_bytes()[i] : decode(c);
}
inline double cached_lightness(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) noexcept {
    if (!a)
        return 0.;
    if (a == 255) {
        const auto& table = linear_bytes();
        return lightness(y(table[r], table[g], table[b]));
    }
    // Undo white-backed coverage *before* the nonlinear transfer.
    // All possible fractional cache values are integer ratios n / alpha.
    struct Partial {
        std::array<double, 255 * 256 / 2> values{};
        Partial() noexcept {
            for (unsigned alpha = 1; alpha < 255; ++alpha)
                for (unsigned i = 0; i <= alpha; ++i)
                    values[alpha * (alpha + 1) / 2 + i] = decode(double(i) / alpha);
        }
    };
    static const Partial partial;
    const auto* row = partial.values.data() + a * (a + 1) / 2;
    auto channel = [&](int value) { return row[std::max(0, value + a - 255)]; };
    return lightness(y(channel(r), channel(g), channel(b)));
}
}  // namespace retas::canvas::lab_d50
