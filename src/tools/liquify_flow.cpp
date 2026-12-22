#include "liquify_flow.hpp"
#include <stdexcept>
#include <limits>

namespace retas::studio {
bool radial_tool(Output t) {
    return t == Output::Expand || t == Output::Pinch || t == Output::Twirl || t == Output::Untwirl;
}
namespace {
VectorPoint spin(VectorPoint center, double x, double y, double angle) {
    const double s = std::sin(angle), c = std::cos(angle);
    return {center.x + c * x - s * y, center.y + s * x + c * y};
}
}  // namespace
Deformation Deformation::local(double x, double y, double scale) const {
    return {kind,
            {(center.x - x) * scale, (center.y - y) * scale},
            {shift.x * scale, shift.y * scale},
            radius * scale,
            feather * scale,
            power};
}
double Deformation::travel() const {
    return kind == Translation ? std::hypot(shift.x, shift.y) : std::abs(power) * radius;
}
VectorPoint Deformation::pull(VectorPoint p) const {
    auto x = p.x - center.x, y = p.y - center.y;
    const double rr = x * x + y * y;
    if (rr >= radius * radius)
        return p;
    auto t = weight(std::sqrt(rr));
    if (kind == Translation)
        return {p.x - shift.x * t, p.y - shift.y * t};
    if (kind == Radial)
        return {p.x - x * power * t, p.y - y * power * t};
    return spin(center, x, y, -power * t);
}
VectorPoint Deformation::push(VectorPoint p) const {
    const double x = p.x - center.x, y = p.y - center.y, r2 = x * x + y * y;
    const auto rr = radius * radius;
    if (r2 >= rr)
        return p;
    const double core = radius - feather;
    if (kind == Translation) {
        auto u = x + shift.x, v = y + shift.y;
        if (u * u + v * v <= core * core)
            return {p.x + shift.x, p.y + shift.y};
        // In the feather, |p + shift*t| = R - feather*t. Use
        // C / (B + sqrt(B*B-A*C)) to avoid cancellation near the rim.
        const double a = feather * feather - shift.x * shift.x - shift.y * shift.y;
        const double b = radius * feather + x * shift.x + y * shift.y, c = rr - r2;
        const auto t = std::clamp(c / (b + std::sqrt(std::max(0., b * b - a * c))), 0., 1.);
        return {p.x + shift.x * t, p.y + shift.y * t};
    }
    if (r2 == 0)
        return p;
    const double r = std::sqrt(r2);
    if (kind == Rotation)
        return spin(center, x, y, power * weight(r));
    if (r <= core * (1. - power))
        return {center.x + x / (1. - power), center.y + y / (1. - power)};
    const double m = power / feather, b = 1. - radius * m;
    const double scale = 2. / (b + std::sqrt(std::max(0., b * b + 4 * m * r)));
    return {center.x + x * scale, center.y + y * scale};
}

std::vector<Deformation> deformation_steps(const ProcessSettings& cfg, ToolPoint a, ToolPoint b, bool pulse,
                                           Rect view) {
    const auto mode = cfg.output;
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double length = std::hypot(dx, dy), radius = .5 * cfg.diameter;
    if (!std::isfinite(length) || !std::isfinite(a.pressure) || !std::isfinite(b.pressure) || !(radius > 0) ||
        cfg.strength > 100 || cfg.hardness > 100)
        throw std::invalid_argument("brush.target");
    if (!cfg.strength || (!length && (!pulse || !radial_tool(mode))))
        return {};
    const double feather = std::max(std::min(radius, 2.5), radius * (1. - cfg.hardness * .01));
    double low = 0, high = 1;
    auto clip = [&](double x, double d, double first, int extent) {
        if (!d)
            return x >= first - radius && x <= first + extent + radius;
        double t = (first - radius - x) / d, u = (first + extent + radius - x) / d;
        if (t > u)
            std::swap(t, u);
        low = std::max(low, t);
        high = std::min(high, u);
        return low <= high;
    };
    if (!clip(a.x, dx, view.x, view.width) || !clip(a.y, dy, view.y, view.height))
        return {};
    const double travel = length * (high - low);
    // Subdivide motion as needed for an invertible radial/translation
    // mapping. Half the feather bounds the displacement gradient below one.
    const double deformation = length ? travel : radius * .025;
    const auto intervals = std::max(1., std::ceil(std::max(4 * travel / radius, 2 * deformation / feather)));
    if (intervals >= INT32_MAX)
        throw std::invalid_argument("brush.target");
    std::vector<Deformation> result;
    for (int i = 1; i <= int(intervals); ++i) {
        double t = std::lerp(low, high, double(i) / intervals);
        double strength = (cfg.inverse ? -1 : 1) * cfg.strength * .01;
        if (cfg.pressure)
            strength *= std::clamp(std::lerp(a.pressure, b.pressure, t), 0., 1.);
        if (!strength)
            continue;
        Deformation step;
        step.center = {std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t)};
        step.radius = radius;
        step.feather = feather;
        if (radial_tool(mode)) {
            step.kind =
                (mode == Output::Twirl || mode == Output::Untwirl) ? Deformation::Rotation : Deformation::Radial;
            auto sign = mode == Output::Pinch || mode == Output::Untwirl ? -1. : 1.;
            step.power = sign * strength * (deformation / intervals) / radius;
        } else {
            auto scale = strength * (high - low) / intervals;
            double x = dx * scale, y = dy * scale;
            step.shift = mode == Output::Left    ? VectorPoint{y, -x}
                         : mode == Output::Right ? VectorPoint{-y, x}
                                                 : VectorPoint{x, y};
        }
        result.push_back(step);
    }
    return result;
}
}  // namespace retas::studio
