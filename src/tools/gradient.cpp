#include "gradient.hpp"
#include "../canvas/process.hpp"
#include "brush/mixing.hpp"
#include "retas/mask_geometry.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

namespace retas::studio {
namespace {
void check(bool ok) {
    if (!ok)
        throw std::invalid_argument("gradient.invalid");
}
void validate_curve(const std::vector<Point>& curve) {
    if (curve.empty())
        return;
    check(curve.size() >= 2 && curve.size() <= 256 && curve.front().x == 0 && curve.back().x == 1);
    double previous = 0;
    for (auto p : curve) {
        check(p.x >= previous && p.x <= 1 && p.y >= 0 && p.y <= 1);
        previous = p.x;
    }
}
std::uint16_t word(double v) {
    return std::uint16_t(std::clamp(v, 0., 65535.) + .5);
}
double adjusted(const brush::Graph& graph, double t) {
    return graph.points.empty() ? t : std::clamp(graph.value(t), 0., 1.);
}
// A deterministic high-frequency threshold follows document coordinates.
// Every tile and every replay samples the same noise, including on undo.
double jitter(int x, int y) {
    std::uint32_t a = std::uint32_t(x) * 0x9e3779b9u + std::uint32_t(y) * 0x85ebca6bu;
    a ^= a >> 16;
    a *= 0x7feb352du;
    a ^= a >> 15;
    a *= 0x846ca68bu;
    a ^= a >> 16;
    return (double(a >> 8) / 16777216. - .5) * 257;
}
}  // namespace
void RampSettings::validate() const {
    check(unsigned(shape) <= 3 && unsigned(edge) <= 3 && unsigned(mix) <= 3 && luminance <= 4 && unsigned(black) <= 2 &&
          unsigned(clear) <= 2 && angle_step >= 0 && angle_step <= 180);
    check(stops.empty() || (stops.size() >= 2 && stops.size() <= 1024));
    double previous = 0;
    for (const auto& stop : stops) {
        check(stop.at >= previous && stop.at <= 1 && unsigned(stop.ink) <= 2);
        validate_curve(stop.rate);
        previous = stop.at;
    }
    validate_curve(density);
}
std::array<double, 6> ramp_transform(const RampSettings& ramp, ToolPoint a, ToolPoint b) {
    const double length = std::hypot(b.x - a.x, b.y - a.y);
    check(std::isfinite(length) && length > 0);
    if (ramp.angle_step > 0) {
        auto step = ramp.angle_step * std::numbers::pi / 180.;
        auto angle = std::round(std::atan2(b.y - a.y, b.x - a.x) / step) * step;
        b.x = a.x + length * std::cos(angle);
        b.y = a.y + length * std::sin(angle);
    }
    if (!ramp.center && (ramp.shape == RampShape::Circle || ramp.shape == RampShape::Ellipse)) {
        a.x = std::midpoint(a.x, b.x);
        a.y = std::midpoint(a.y, b.y);
    }
    const double dx = b.x - a.x, dy = b.y - a.y;
    if (ramp.shape == RampShape::Ellipse) {
        const auto rx = std::max(.5, std::abs(dx)), ry = std::max(.5, std::abs(dy));
        return {1 / rx, 0., -a.x / rx, 0., 1 / ry, -a.y / ry};
    }
    const auto len2 = dx * dx + dy * dy;
    check(len2 > 0);
    return {dx / len2, dy / len2, -(dx * a.x + dy * a.y) / len2, -dy / len2, dx / len2, (dy * a.x - dx * a.y) / len2};
}
Ramp::Ramp(const RampSettings& s, Pixel fg, Pixel bg)
    : shape_(s.shape), edge_(s.edge), space_(brush::plot::MixSpace::Method(s.mix), s.luminance), reverse_(s.reverse),
      dither_(s.dither) {
    s.validate();
    check(!s.stops.empty());
    for (const auto& node : s.stops) {
        auto p = node.ink == RampInk::Primary     ? fg
                 : node.ink == RampInk::Secondary ? bg
                                                  : Pixel{node.rgb[0], node.rgb[1], node.rgb[2], 65535};
        p.a = word(double(p.a) * node.opacity / 65535.);
        stops_.push_back({node.at, p, space_.forward(p), {node.rate}});
    }
}
Pixel Ramp::color(double value) const {
    if (reverse_)
        value = 1 - value;
    if (value < stops_.front().at)
        return stops_.front().ink;
    if (value >= stops_.back().at)
        return stops_.back().ink;
    const auto upper =
        std::upper_bound(stops_.begin(), stops_.end(), value, [](double v, const Stop& s) { return v < s.at; });
    const auto& a = *std::prev(upper);
    const auto& b = *upper;
    const double t = adjusted(a.curve, (value - a.at) / (b.at - a.at));
    if (t <= 0 || a.ink == b.ink)
        return a.ink;
    if (t >= 1)
        return b.ink;
    auto alpha = word(std::lerp(double(a.ink.a), double(b.ink.a), t));
    if (!a.ink.a || !b.ink.a) {
        auto p = a.ink.a ? a.ink : b.ink;
        p.a = alpha;
        return p;
    }
    auto channel = [t](double u, double v) { return word(std::lerp(u, v, t)); };
    const auto& x = a.components;
    const auto& y = b.components;
    return space_.inverse({channel(x.r, y.r), channel(x.g, y.g), channel(x.b, y.b), alpha});
}
Pixel Ramp::preview(double t) const {
    check(std::isfinite(t));
    return color(std::clamp(t, 0., 1.));
}
Pixel Ramp::sample(double u, double v, int x, int y) const {
    double t = u;
    if (shape_ == RampShape::Circle || shape_ == RampShape::Ellipse)
        t = std::hypot(u, v);
    if (shape_ == RampShape::Mirror)
        t = std::abs(u);
    if (!std::isfinite(t))
        return {};
    switch (edge_) {
    case RampEdge::Clip:
        if (t < 0 || t > 1)
            return {};
        break;
    case RampEdge::Extend:
        t = std::clamp(t, 0., 1.);
        break;
    case RampEdge::Repeat:
        t -= std::floor(t);
        break;
    case RampEdge::Reflect:
        t = std::abs(std::remainder(t, 2.));
        break;
    }
    auto c = color(t);
    if (dither_ && t > 0 && t < 1 && c.a) {
        auto delta = jitter(x, y);
        auto dither = [&](std::uint16_t v) { return v && v != 65535 ? word(v + delta) : v; };
        c = {dither(c.r), dither(c.g), dither(c.b), dither(c.a)};
    }
    return c;
}

// Each connected region chooses two dominant boundary colours. A tiny
// speck near a pixel must not replace one of the two long contour lines.
ContourRamp::ContourRamp(Rect area, const BinaryMask& mask, int width, int height, const RampSettings& cfg, Pixel fg,
                         const std::function<Pixel(int, int)>& sample, std::stop_token stop, bool diagonal)
    : area_(area) {
    cfg.validate();
    check(area.x >= 0 && area.y >= 0 && area.width > 0 && area.height > 0 && area.width <= width - area.x &&
          area.height <= height - area.y);
    auto poll = [&] {
        if (stop.stop_requested())
            throw std::runtime_error("fill.cancelled");
    };
    auto output = [&](int x, int y) -> Entry& { return samples_[std::size_t(y - area.y) * area.width + (x - area.x)]; };
    samples_.resize(std::size_t(area.width) * area.height);
    std::array<double, 256> curve;
    brush::Graph graph{cfg.density};
    for (unsigned i = 0; i < curve.size(); ++i)
        curve[i] = adjusted(graph, i / 255.) * 65536.;
    auto weight = [&](double t) {
        const auto pos = std::clamp(t * 255., 0., 255.);
        auto left = unsigned(pos);
        return unsigned(left == 255 ? curve.back() : std::lerp(curve[left], curve[left + 1], pos - left));
    };
    struct Run {
        int y, begin, end;
    };
    struct Group {
        Pixel color;
        std::size_t count;
    };
    struct Site {
        int x, y;
        unsigned group;
    };
    auto rank = [](Pixel c) {
        // Low alpha comes first. With the same alpha, the response graph
        // runs from dark to light, independent of which wall was drawn first.
        return .298912 * c.r + .586611 * c.g + .114478 * c.b;
    };
    auto first = [&](Pixel a, Pixel b) { return a.a != b.a ? a.a < b.a : rank(a) > rank(b); };
    std::vector<Run> runs;
    std::vector<Site> edge;
    std::vector<Group> colors;
    std::map<Pixel, unsigned> lookup;
    std::vector<std::uint8_t> labels;
    std::vector<double> fields;
    BinaryMask pending = mask, seen(width, height);
    auto surround = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= width || y >= height || mask.test(x, y) || seen.test(x, y))
            return;
        auto c = sample(x, y);
        auto use = !c.a ? cfg.clear : (!c.r && !c.g && !c.b) ? cfg.black : BoundaryInk::Include;
        if (use == BoundaryInk::Ignore)
            return;
        if (use == BoundaryInk::Primary)
            c = fg;
        if (!c.a)
            c = {};
        check(colors.size() < UINT_MAX);
        auto [it, fresh] = lookup.try_emplace(c, unsigned(colors.size()));
        if (fresh)
            colors.push_back({c, 0});
        ++colors[it->second].count;
        edge.push_back({x, y, it->second});
        seen.set(x, y);
    };
    auto collect = [&](int x, int y) {
        int left = x, right = x + 1;
        while (left > area.x && pending.test(left - 1, y))
            --left;
        while (right < area.x + area.width && pending.test(right, y))
            ++right;
        runs.push_back({y, left, right});
        surround(left - 1, y);
        surround(right, y);
        for (int i = left; i < right; ++i) {
            pending.set(i, y, false);
            surround(i, y - 1);
            surround(i, y + 1);
        }
        return right;
    };
    for (int y = area.y; y < area.y + area.height; ++y) {
        poll();
        for (int x = area.x; x < area.x + area.width; ++x) {
            if (!pending.test(x, y))
                continue;
            runs.clear();
            edge.clear();
            colors.clear();
            lookup.clear();
            collect(x, y);
            int left = x, top = y, right = x, bottom = y;
            for (std::size_t i = 0; i < runs.size(); ++i) {
                if (!(i & 255))
                    poll();
                const auto span = runs[i];
                left = std::min(span.begin, left);
                right = std::max(span.end, right);
                top = std::min(top, span.y);
                bottom = std::max(bottom, span.y);
                for (auto v : {span.y - 1, span.y + 1}) {
                    if (v < area.y || v >= area.y + area.height)
                        continue;
                    for (auto u = span.begin - int(diagonal); u < span.end + int(diagonal);) {
                        if (pending.test(u, v))
                            u = collect(u, v);
                        else
                            ++u;
                    }
                }
            }
            if (colors.empty())
                continue;
            for (auto& s : edge)
                seen.set(s.x, s.y, false);
            unsigned a = 0, b = 0;
            for (unsigned c = 1; c < colors.size(); ++c) {
                if (colors[c].count > colors[a].count) {
                    b = a;
                    a = c;
                } else if (b == a || colors[c].count > colors[b].count)
                    b = c;
            }
            if (first(colors[a].color, colors[b].color))
                std::swap(a, b);
            check(colors_.size() < UINT_MAX);
            auto tint = unsigned(colors_.size());
            colors_.push_back({colors[a].color, colors[b].color});
            // The one-pixel ring includes end points on any of the four
            // sides. Empty positions on the ring are not distance seeds.
            const int w = right - left + 2, h = bottom - top + 3;
            auto pos = [&](int u, int v) { return std::size_t(v - top + 1) * w + (u - left + 1); };
            if (a != b) {
                labels.assign(std::size_t(w) * h, 0);
                fields.resize(labels.size());
                for (auto& s : edge)
                    if (s.group == a || s.group == b)
                        labels[pos(s.x, s.y)] = s.group == a ? 1 : 2;
                canvas::boundary_weights(labels, fields, w, h, stop);
            }
            for (auto span : runs) {
                poll();
                for (int u = span.begin; u < span.end; ++u)
                    output(u, span.y) = {tint, a == b ? 0 : weight(fields[pos(u, span.y)])};
            }
        }
    }
}
std::optional<Pixel> ContourRamp::color(int x, int y) const {
    if (!area_.contains(x, y))
        return {};
    const auto entry = samples_[std::size_t(y - area_.y) * area_.width + (x - area_.x)];
    if (entry.pair == UINT_MAX)
        return {};
    const auto& pair = colors_[entry.pair];
    const auto& a = pair[0];
    const auto& b = pair[1];
    const auto& left = a.a ? a : b;
    const auto& right = b.a ? b : a;
    auto mix = [t = entry.weight](std::uint16_t first, std::uint16_t second) {
        return std::uint16_t((std::uint32_t(first) * (65536u - t) + std::uint32_t(second) * t) >> 16);
    };
    return Pixel{mix(left.r, right.r), mix(left.g, right.g), mix(left.b, right.b), mix(a.a, b.a)};
}
}  // namespace retas::studio
