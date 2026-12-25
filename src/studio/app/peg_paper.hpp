#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace retas::studio::peg_paper {
// Layout in a 24-unit square. Keep the punched edge registered at the top.
// Fold about a slightly diagonal axis so the free corner leads the motion.
constexpr int segments = 24;
constexpr int frames = 48;
constexpr int rate = 30;
constexpr float width = 18.8f;
constexpr float length = width / std::numbers::sqrt2_v<float>;
constexpr float left = 2.3f;
constexpr float hinge = 5.55f;
constexpr float hole_y = hinge + 3.1f;
constexpr float center = left + width * .5f;
constexpr float punched = 4.45f;
struct Vertex {
    float across{}, reach{}, lift{};
    float x() const { return left + across + .155f * lift; }
    float y() const { return hinge + .97f * reach + .22f * lift; }
};
using Outline = std::array<Vertex, segments * 3 + 1>;
inline Vertex curl(float x, float y, float bend) {
    constexpr float skew = -.125f;
    constexpr float normal = .992156742f;
    const float distance = (y - punched) * normal + (x - .5f * width) * skew;
    if (distance <= 0 || bend <= 0)
        return {x, y, 0};
    // The midpoint tangent of every strip has unit length. Accumulate its
    // in-plane shortening and height before projecting into the icon.
    const float ds = distance / segments;
    float shorter = 0.f, up = 0.f;
    for (int i = 0; i < segments; ++i) {
        const float u = (i + .5f) * ds / (length - punched);
        const float angle = bend * 2.27f * std::sin(u * std::numbers::pi_v<float> * .5f);
        shorter += (1.f - std::cos(angle)) * ds;
        up += std::sin(angle) * ds;
    }
    return {x - shorter * skew, y - shorter * normal, up};
}
inline Outline fold(float bend) {
    Outline edge{};
    for (int i = 0; i <= segments; ++i) {
        const float t = float(i) / segments;
        edge[i] = curl(0, t * length, bend);
        edge[i + segments] = curl(t * width, length, bend);
        edge[i + segments * 2] = curl(width, (1.f - t) * length, bend);
    }
    return edge;
}
inline float smooth(float x) {
    x = std::clamp(x, 0.f, 1.f);
    return x * x * (3.f - 2.f * x);
}
inline std::array<float, 3> heights(float t) {
    const float rise = smooth((t - .025f) / .34f);
    return {0.f, .70f * rise * (1.f - smooth((t - .39f) / .31f)), rise * (1.f - smooth((t - .605f) / .35f))};
}
}  // namespace retas::studio::peg_paper
