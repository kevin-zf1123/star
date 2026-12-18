#include "ribbon.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace retas::brush::plot {
RibbonPatch::RibbonPatch(const Stamp& stamp, const Pattern& texture) {
    const auto& r = *stamp.ribbon;
    bitmap_ = texture.tip(std::max(r.from.radius, r.to.radius), stamp.aa);
    along_u_ = r.turn & 1;
    aa_ = stamp.aa != 0;
    auto cross_section = [&](const RibbonNode& node, double t, double sign) {
        auto a = sign > 0 ? 0. : 1.;
        if (stamp.tip.horizontal)
            a = 1. - a;
        double u{}, v{};
        switch (r.turn) {
        case 0:
            u = a;
            v = t;
            break;
        case 1:
            u = t;
            v = 1 - a;
            break;
        case 2:
            u = 1 - a;
            v = 1 - t;
            break;
        case 3:
            u = 1 - t;
            v = a;
            break;
        default:
            throw std::invalid_argument("Brush strip orientation");
        }
        return Vertex{node.position.x - sign * node.radius * std::sin(node.direction),
                      node.position.y + sign * node.radius * std::cos(node.direction),
                      bitmap_.width * u,
                      bitmap_.height * v};
    };
    corners_ = {cross_section(r.from, r.first, 1),
                cross_section(r.from, r.first, -1),
                cross_section(r.to, r.last, -1),
                cross_section(r.to, r.last, 1)};
}
Point RibbonPatch::extent(double x, double y) const {
    Point r;
    for (auto p : corners_) {
        r.x = std::max(r.x, std::abs(p.x - x));
        r.y = std::max(r.y, std::abs(p.y - y));
    }
    return r;
}
int RibbonPatch::sample(double u, double v, TipSample* color) const {
    if (!std::isfinite(u) || !std::isfinite(v))
        return 0;
    if (along_u_) {
        if (v < 0 || v >= bitmap_.height)
            return 0;
        u = std::clamp(u, 0., double(bitmap_.width - 1));
    } else {
        if (u < 0 || u >= bitmap_.width)
            return 0;
        v = std::clamp(v, 0., double(bitmap_.height - 1));
    }
    if (color)
        color->add(bitmap_, std::size_t(v) * bitmap_.width + std::size_t(u));
    return bitmap_.at(int(u), int(v));
}
void RibbonPatch::row(int left, int y, std::span<std::uint16_t> weights, int flow, TipColors colors) const {
    const bool tinted = !bitmap_.tones.empty() && !colors.alpha_only;
    std::array<TipSample, Raster::tile_side> tint{};
    if (weights.size() > tint.size() || (!colors.output.empty() && colors.output.size() != weights.size()))
        throw std::invalid_argument("Mismatched ribbon row");
    std::fill(weights.begin(), weights.end(), 0);
    const int samples = aa_ ? 2 : 1;
    for (int iy = 0; iy < samples; ++iy) {
        const double scan = y + iy * .5;
        std::array<Vertex, 4> hits{};
        unsigned count{};
        for (unsigned i = 0; i < 4; ++i) {
            auto a = corners_[i], b = corners_[(i + 1) % 4];
            if (b.y < a.y)
                std::swap(a, b);
            if (scan < a.y || scan >= b.y || b.y - a.y <= 1e-8)
                continue;
            const double t = (scan - a.y) / (b.y - a.y);
            auto p = Vertex{std::lerp(a.x, b.x, t), scan, std::lerp(a.u, b.u, t), std::lerp(a.v, b.v, t)};
            unsigned pos = count++;
            while (pos && hits[pos - 1].x > p.x) {
                hits[pos] = hits[pos - 1];
                --pos;
            }
            hits[pos] = p;
        }
        // Sorting and pairing the intersections also covers a folded strip
        // at an abrupt turn. Its two spans have independent texture gradients.
        for (unsigned i = 1; i < count; i += 2) {
            const auto& a = hits[i - 1];
            const auto& b = hits[i];
            if (!(a.x < b.x))
                continue;
            const auto du = (b.u - a.u) / (b.x - a.x), dv = (b.v - a.v) / (b.x - a.x);
            for (std::size_t k = 0; k < weights.size(); ++k) {
                const double x = left + double(k);
                if (x + .5 < a.x)
                    continue;
                if (x >= b.x)
                    break;
                for (int ix = 0; ix < samples; ++ix) {
                    const double pos = x + ix * .5;
                    if (pos < a.x || pos >= b.x)
                        continue;
                    weights[k] += static_cast<std::uint16_t>(
                        sample(a.u + (pos - a.x) * du, a.v + (pos - a.x) * dv, tinted ? &tint[k] : nullptr));
                }
            }
        }
    }
    if (tinted) {
        for (std::size_t i = 0; i < weights.size(); ++i)
            weights[i] = tint[i].resolve(colors, bitmap_.channels(), samples * samples, flow, i);
        return;
    }
    for (auto& q : weights)
        q = std::uint16_t(int(q) * flow / (255 * samples * samples));
}
} // namespace retas::brush::plot
