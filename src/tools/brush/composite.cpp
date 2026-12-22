#include "retas/brush/engine.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace retas::brush {
namespace {
using enum Composite;
using RGB = std::array<int, 3>;
constexpr int Q = 32768;
int rounded(std::int64_t n) {
    return int((n + Q / 2) >> 15);
}
int byte(int v) {
    return std::clamp(v, 0, 255);
}
int q8(int n) {
    return n > 0 ? (n - 1) >> 7 : 0;
}
int interpolate(int d, int s, int p) {
    return rounded((Q - p) * d + p * s);
}
int luma(RGB c) {
    return (19661 * c[0] + 38666 * c[1] + 7209 * c[2] + 32768) >> 16;
}
int saturation(RGB c) {
    return std::ranges::max(c) - std::ranges::min(c);
}
RGB set_saturation(RGB c, int s) {
    auto [lo, hi] = std::ranges::minmax(c);
    for (int& v : c)
        v = lo == hi ? 0 : ((v - lo) * s + (hi - lo) / 2) / (hi - lo);
    return c;
}
RGB set_luma(RGB c, int y) {
    int delta = y - luma(c);
    for (auto& v : c)
        v += delta;
    auto [lo, hi] = std::ranges::minmax(c);
    for (auto& v : c) {
        if (lo < 0)
            v = y + (v - y) * y / (y - lo);
        if (hi > 255)
            v = y + (v - y) * (255 - y) / (hi - y);
        v = byte(v);
    }
    return c;
}
int burn(int d, int s) {
    return d + s < 255 ? 0 : d == 255 || !s ? 255 : 255 - 255 * (255 - d) / s;
}
int dodge(int d, int s) {
    return d + s > 255 ? 255 : s == 255 ? 0 : 255 * d / (255 - s);
}
int overlay(int d, int s) {
    return d <= 127 ? (2 * d * s + 127) / 255 : 2 * (d + s - (d * s + 127) / 255) - 255;
}
int soft(int d, int s) {
    if (s <= 127)
        return d - ((255 - 2 * s) * d * (255 - d) + 32512) / 65025;
    if (d <= 63)
        return d + int(((2 * s - 255) * std::int64_t(d) * ((16 * d - 3060) * d + 195075) + 8290687) / 16581375);
    return d + int((2 * s - 255) * (std::sqrt(d * .0039215686) - d * .0039215686) + .5);
}
int channel(Composite mode, int d, int s) {
    switch (mode) {
    case Darken:
        return std::min(d, s);
    case Lighten:
        return std::max(d, s);
    case Burn:
        return burn(d, s);
    case LinearBurn:
        return std::max(0, d + s - 255);
    case Subtract:
        return std::max(d - s, 0);
    case Dodge:
        return dodge(d, s);
    case Add:
        return std::min(d + s, 255);
    case Overlay:
        return overlay(d, s);
    case SoftLight:
        return soft(d, s);
    case HardLight:
        return overlay(s, d);
    case VividLight:
        if (s == 0 || s == 255)
            return s;
        if (s >= 128)
            return !d ? 0 : std::min(255, (255 * d + 255 - s) / (510 - 2 * s));
        return d == 255 ? 255 : std::max(0, (s + 255 * (2 * s + d) - 65025) / (2 * s));
    case LinearLight:
        return byte(d + 2 * s - 255);
    case PinLight:
        return s > 127 ? std::max(d, 2 * s - 255) : std::min(d, 2 * s);
    case HardMix:
        return d + s - int(d < 128) >= 255 ? 255 : 0;
    case Difference:
        return std::abs(d - s);
    case Exclusion:
        return byte((255 * (d + s) - 2 * d * s + 127) / 255);
    case Divide:
        return d == 0 ? 0 : s == 0 ? 255 : std::min(255, (255 * d + s / 2) / s);
    default:
        return s;
    }
}
}  // namespace
bool supported_composite(unsigned n) {
    return n <= 36 && n != 28 && n != 30;
}
Pixel composite(Pixel original, Pixel ink, Composite mode, int coverage, int opacity) {
    if (!supported_composite(unsigned(mode)))
        throw std::invalid_argument("Unsupported brush composite");
    const int source_alpha = rounded(std::clamp(opacity, 0, Q) * std::int64_t(ink.a + 1) / 2);
    const int raw = std::clamp(coverage, 0, Q);
    int p = mode == ReplaceAlpha ? raw : rounded(std::int64_t(raw) * source_alpha);
    if (!p)
        return original;
    const int a = original.a / 257;
    RGB d{original.r / 257, original.g / 257, original.b / 257}, s{ink.r / 257, ink.g / 257, ink.b / 257};
    auto pack = [](RGB c, int alpha) { return Pixel::rgba8(byte(c[0]), byte(c[1]), byte(c[2]), byte(alpha)); };
    switch (mode) {
    case Erase:
        return pack(d, rounded((Q - p) * a));
    case CompareErase:
        return pack(d, std::min(a, 255 - q8(p)));
    case CompareDensity:
        return a <= q8(p) ? pack(s, q8(p)) : original;
    case Darker:
        if (luma(d) < luma(s))
            return original;
        break;
    case Lighter:
        if (luma(d) > luma(s))
            return original;
        break;
    case Hue:
        s = set_luma(set_saturation(s, saturation(d)), luma(d));
        break;
    case Saturation:
        s = set_luma(set_saturation(d, saturation(s)), luma(d));
        break;
    case Color:
        s = set_luma(s, luma(d));
        break;
    case Luminosity:
        s = set_luma(d, luma(s));
        break;
    default:
        break;
    }
    if (mode == ReplaceAlpha) {
        // This mode separates stroke opacity (the target) from tip coverage.
        const auto t = q8(source_alpha);
        if (p == Q)
            return pack(s, t);
        const int next = rounded(p * t + (Q - p) * a);
        if (!t)
            return pack(d, next);
        if (!a)
            return pack(s, next);
        int w = next ? std::min(Q, p * t / next) : 0;
        for (int i = 0; i < 3; ++i)
            d[i] = interpolate(d[i], s[i], w);
        return pack(d, next);
    }
    if (mode == Multiply) {
        if (a == 0)
            return pack(s, q8(p));
        int next = a + rounded((255 - a) * p);
        const std::int64_t denom = 255LL * Q * next;
        for (int i = 0; i < 3; ++i) {
            if (p == Q)
                d[i] = ((65025 - a * (255 - d[i])) * s[i] + 32512) / 65025;
            else {
                auto n = (((255LL - s[i]) * p - 255LL * Q) * d[i] + 255LL * Q * s[i]) * a + denom / 2;
                d[i] = byte(s[i] - int(n / denom));
            }
        }
        return pack(d, next);
    }
    const bool white = mode == Darken || mode == LinearBurn || mode == Subtract || mode == HardLight ||
                       mode == Difference || mode == Exclusion;
    bool grow = mode == Normal || mode == Behind || mode == Luminosity || white;
    if (!grow && !a)
        return original;
    int next = grow ? rounded(255 * p + (Q - p) * a) : a;
    int weight = grow && next ? std::min(Q, 255 * p / next) : p;
    if (mode == Behind && next)
        weight = (255 - a) * p / next;
    if (!a)
        next = q8(p);
    for (int i = 0; i < 3; ++i) {
        const int base = white ? (a * d[i] + 255 * (255 - a) + 127) / 255 : d[i];
        switch (mode) {
        case GlowDodge:
            d[i] = dodge(d[i], rounded(p * s[i]));
            break;
        case GlowAdd:
            d[i] = byte(d[i] + rounded(p * s[i]));
            break;
        case DodgeWhite:
        case BurnBlack:
            d[i] = byte(d[i] + (mode == DodgeWhite ? 1 : -1) * ((p * p) >> 24));
            break;
        case Screen:
            d[i] = d[i] + int((std::int64_t(s[i]) * (255 - d[i]) * p + 4177920) / 8355840);
            break;
        default: {
            const auto value = channel(mode, base, s[i]);
            d[i] = !a ? value : interpolate(d[i], value, weight);
            break;
        }
        }
    }
    return pack(d, next);
}
}  // namespace retas::brush
