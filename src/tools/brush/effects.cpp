#include "color_row.hpp"
#include "edge_window.hpp"
#include "effects.hpp"
#include "taper.hpp"
#include "retas/capacity.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
namespace retas::brush::plot {
namespace {
using Wide = std::int64_t;
int rounded(Wide numerator, int denominator = one) {
    return int((numerator + denominator / 2) / denominator);
}
int byte(int n) {
    return std::clamp(n, 0, 255);
}
double unit(double v) {
    return std::clamp(v, 0., 1.);
}
Rect merge(Rect a, Rect b) {
    if (a.width <= 0)
        return b;
    if (b.width <= 0)
        return a;
    int x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, std::max(a.x + a.width, b.x + b.width) - x, std::max(a.y + a.height, b.y + b.height) - y};
}
Rect expanded(Rect r, int extent, const Raster& base) {
    if (r.width <= 0)
        return {};
    auto x = std::max(0, r.x - extent), y = std::max(0, r.y - extent);
    return {x,
            y,
            int(std::min<Wide>(base.width, Wide(r.x) + r.width + extent)) - x,
            int(std::min<Wide>(base.height, Wide(r.y) + r.height + extent)) - y};
}
int op(int mode, int c, int h) {
    switch (mode) {
    case 3:
        return std::max(0, c - h);
    case 4:
        return std::min(c, h);
    case 5:
        return std::max(c, h);
    case 7:
        return c <= 127 ? (2 * c * h + 127) / 255 : 2 * (c + h - (c * h + 127) / 255) - 255;
    case 8:
        return c + h > 255 ? 255 : h == 255 ? 0 : 255 * c / (255 - h);
    case 9:
        return c + h < 255 ? 0 : c == 255 || !h ? 255 : 255 - 255 * (255 - c) / h;
    case 10:
        return std::max(0, c + h - 255);
    case 11:
        return byte(2 * c + h - 255);
    case 12:
        return c <= 127 ? (510 - 2 * h) * c / 255 : 255 - 2 * h * (255 - c) / 255;
    default:
        return h;
    }
}
} // namespace
int combine_masks(int mode, int p, int q, int g) {
    if (g <= 0)
        return 0;
    const auto cap = [&](int n) { return std::clamp(n, 0, g); };
    const auto mul = [&](Wide v) { return rounded(v, g); };
    switch (mode) {
    case 0:
        return !q ? p : !p ? q : cap(mul(Wide(q) * g + Wide(g - q) * p));
    case 1:
        return std::min(g, mul(Wide(p) * q));
    case 2:
        return std::min(g, p + q);
    case 3:
        return std::max(0, p - q);
    case 4:
        return std::min(p, q);
    case 5:
        return std::max(p, q);
    case 6:
        return cap(p + q - mul(Wide(p) * q));
    case 7:
        return 2 * p < g ? cap(mul(2LL * p * q)) : cap(2 * (p + q - mul(Wide(p) * q)) - g);
    case 8:
        return p + q > g ? g : q >= g ? 0 : std::min(g, rounded(Wide(p) * g, g - q));
    case 9:
        return p + q < g ? 0 : !q || p >= g ? g : cap(g - rounded(Wide(g - p) * g, q));
    case 10:
        return cap(p + q - g);
    case 11:
        return cap(2 * p + q - g);
    case 12:
        p = cap(p);
        q = cap(q);
        return 2 * p >= g ? g - mul(2LL * q * (g - p)) : mul(2LL * p * (g - q));
    }
    throw std::invalid_argument("Unknown dual brush mode");
}
Coat combine_brushes(int mode, bool rgb, Coat primary, Coat secondary) {
    const int p = primary.coverage, q = secondary.coverage;
    if (!rgb)
        return {combine_masks(mode, p, q), p ? primary.color : secondary.color};
    if (!q)
        return primary;
    const bool white = mode == 3 || mode == 4 || mode == 10 || mode == 12;
    const bool expand = mode == 0 || mode == 1 || white;
    if (!p && !expand)
        return primary;
    const int next = expand ? rounded(Wide(p) * (one - q) + Wide(one) * q) : p;
    const int w = expand ? int(Wide(one) * q / next) : q;
    auto part = [&](int c, int h) {
        auto lerp = [&](int a, int b) { return rounded(Wide(one - w) * a + Wide(w) * b); };
        if (mode == 0)
            return lerp(c, h);
        if (mode == 1) {
            if (!p)
                return h;
            Wide den = 255LL * one * next;
            Wide v = ((Wide(255 - h) * q - 255LL * one) * c + 255LL * one * h) * p;
            return byte(h - int((v + den / 2) / den));
        }
        if (mode == 2)
            return byte(c + rounded(h * q));
        if (mode == 6)
            return byte(c + int((Wide(h) * q * (255 - c) + 4177920) / 8355840));
        int base = white && p < one ? (p * c + 255 * (one - p) + 127) >> 15 : c;
        return byte(lerp(c, op(mode, base, h)));
    };
    auto a = primary.color, b = secondary.color;
    return {next,
            Pixel::rgba8(part(a.r >> 8, b.r >> 8),
                         part(a.g >> 8, b.g >> 8),
                         part(a.b >> 8, b.b >> 8),
                         unsigned(rounded(Wide(one - w) * (a.a >> 8) + Wide(w) * (b.a >> 8))))};
}
Coat vivid(Coat source, int mask, double strength, double v) {
    if (!source.coverage || mask <= 0 || strength == 0)
        return source;
    const double alpha = double(source.coverage) / one, t = strength * mask / one;
    const auto& c = source.color;
    const double low = std::min({c.r, c.g, c.b}) / 65535., high = std::max({c.r, c.g, c.b}) / 65535.,
                 range = high - low;
    const auto target = unit(alpha * (1.5 + .5 * high));
    const auto next = (1 - t) * alpha + t * target;
    if (next <= 1e-8)
        return {};
    const auto upper =
        high <= 1e-8 ? 0. : unit(target + alpha * ((1 - 1.6 * v) * low + (.5 + 1.6 * v) * high - 1.5));
    const auto lower =
        range <= 1e-8
            ? upper
            : unit(target - alpha * ((5 - 1.6 * v) * range < 1 ? (3.5 - 1.6 * v) * high - (5 - 1.6 * v) * low + 1.5
                                                               : (1 - .8 * v) * high - (2.5 - .8 * v) * low + 2));
    auto part = [&](double channel) {
        const auto f = channel / 65535.;
        const auto numerator = range <= 1e-8 ? upper : unit(std::lerp(lower, upper, (f - low) / range));
        return std::uint16_t(unit(((1 - t) * alpha * f + t * numerator) / next) * 65535 + .50000001);
    };
    return {int(unit(next) * one + .50000001), {part(c.r), part(c.g), part(c.b), c.a}};
}
Coat MaterialSurface::at(int x, int y) const {
    if (x < 0 || y < 0)
        return {};
    constexpr int side = Raster::tile_side;
    const TileCoord key{x / side, y / side};
    const auto i = (y % side) * side + x % side;
    int q = 0;
    if (auto final = wet.textured.find(key); final != wet.textured.end())
        q = final->second->at(i);
    else if (auto it = mask.find(key); it != mask.end())
        q = it->second->at(i);
    Pixel p = color;
    if (q && !wet.pigment.empty())
        if (auto it = wet.pigment.find(key); it != wet.pigment.end())
            p = it->second->at(i);
    return {(q * opacity) >> 15, p};
}
Effects::Effects(const Stroke& record, const Raster& base) : stroke_(record), resolved_(base) {
    const auto& style = *record.style;
    if (style.edge && !style.dual_enabled) {
        auto px = [&](double v, int u) {
            auto n = pixels_in(v, u, base.resolution);
            if (!std::isfinite(n) || n > capacity::extent)
                throw std::invalid_argument("Brush edge extent");
            return n;
        };
        radius_ = px(style.edge_radius, style.edge_unit);
        if (style.edge_mode == 0 && style.edge_after)
            softness_ = px(style.edge_blur, style.edge_blur_unit);
    }
}
void Effects::mark(Rect box) {
    if (box.width <= 0)
        return;
    dirty_ = true;
    pending_ = merge(pending_, box);
    if (predicting_)
        preview_ = merge(preview_, box);
    else
        total_ = merge(total_, box);
}
Rect Effects::area() const {
    return expanded(merge(total_, preview_), int(std::ceil(softness_)), resolved_);
}
const Raster&
Effects::resolve(const Raster& base, const MaterialSurface& primary, const MaterialSurface* second, bool finished) {
    const auto& style = *stroke_.style;
    if (finished && !done_ && style.edge && style.edge_after && !second) {
        pending_ = merge(pending_, total_);
        dirty_ = true;
    }
    done_ = finished;
    if (!dirty_)
        return resolved_;
    auto box = merge(pending_, last_tip_);
    const bool edge = !second && radius_ >= 1e-8 && (!style.edge_after || finished);
    if (edge)
        box = expanded(box, int(std::ceil(radius_) + std::ceil(softness_)), base);
    changed_ = merge(changed_, box);
    if (edge)
        render_edge(base, primary, box);
    else {
        const int opacity = fixed(style.opacity);
        for (int y = box.y; y < box.y + box.height; ++y)
            for (int x = box.x; x < box.x + box.width; ++x) {
                auto src = primary.at(x, y);
                if (second)
                    src = combine_brushes(style.dual_mode, style.dual_rgb, src, second->at(x, y));
                auto result = composite(base.pixel(x, y), src.color, style.blend, src.coverage, opacity);
                if (result != resolved_.pixel(x, y))
                    resolved_.set_pixel(x, y, result);
            }
    }
    last_tip_ = preview_;
    pending_ = {};
    dirty_ = false;
    return resolved_;
}
namespace {
// A deterministic, canvas-anchored permutation. It does not consume the
// brush random stream, so preview tiling cannot move the edge grain.
int grain(int x, int y) {
    int n = 0;
    for (int i = 0; i < 4; ++i)
        n = (n << 2) | (((x ^ y) >> i & 1) << 1) | (y >> i & 1);
    return n;
}
Coat classic(Coat p, double distance, int maximum, int x, int y, double radius, const Style& style) {
    if (!p.coverage || distance > radius + 1)
        return p;
    auto a = std::clamp(style.edge_opacity, .01, 1.);
    auto part = distance <= 1 ? 3 * a : (radius + 1 - distance) * 10 * a / (radius + 1);
    const double delta = (.95 + .0004 * grain(x, y)) * part * maximum;
    const auto amount = p.coverage + delta;
    const auto peak = std::max({p.color.r, p.color.g, p.color.b});
    if (peak && style.edge_darkness) {
        const auto multiplier =
            std::max(0., 1. - std::lround(200 * style.edge_darkness) * 257. * delta / (amount * peak));
        auto scale = [&](unsigned n) { return std::uint16_t(std::min(65535., n * multiplier + .50000001)); };
        p.color = {scale(p.color.r), scale(p.color.g), scale(p.color.b), p.color.a};
    }
    p.coverage = std::min(one, int(amount + .50000001));
    return p;
}
// The vivid mask has two integer passes. A two-dimensional floating mean
// would move weak edges because the horizontal division must truncate first.
struct Means {
    std::vector<int> horizontal, empty;
    std::vector<int> mask;
    void build(const MaterialSurface& plane, Rect box, const Raster& base, int radius, int gain) {
        if (!radius)
            return;
        const int side = 2 * radius + 1;
        const int top = std::max(0, box.y - radius), bottom = std::min(base.height, box.y + box.height + radius);
        horizontal.resize(std::size_t(bottom - top) * box.width);
        empty.resize(horizontal.size());
        mask.resize(std::size_t(box.height) * box.width);
        auto sum_windows = [&](int first, int count, int limit, auto get, auto put) {
            Wide total{}, zeros{};
            auto add = [&](int i, int amount) {
                auto [q, z] = get(i);
                total += Wide(q) * amount;
                zeros += Wide(z) * amount;
            };
            int left = first - radius, right = first + radius;
            if (left < 0)
                add(0, -left);
            for (int i = std::max(0, left); i <= std::min(limit - 1, right); ++i)
                add(i, 1);
            if (right >= limit)
                add(limit - 1, right - limit + 1);
            for (int j = 0; j < count; ++j, ++left, ++right) {
                put(j, int(total / side), zeros);
                add(std::max(0, left), -1);
                add(std::min(limit - 1, right + 1), 1);
            }
        };
        for (int y = top; y < bottom; ++y) {
            const auto i = std::size_t(y - top) * box.width;
            sum_windows(
                box.x,
                box.width,
                base.width,
                [&](int x) {
                    const int q = plane.at(x, y).coverage;
                    return std::pair{q, int(!q)};
                },
                [&](int x, int amount, Wide zeros) {
                    horizontal[i + x] = amount;
                    empty[i + x] = int(zeros);
                });
        }
        const auto denominator = Wide(side) * side - 1;
        for (int x = 0; x < box.width; ++x) {
            sum_windows(
                box.y,
                box.height,
                base.height,
                [&](int y) {
                    const auto index = std::size_t(std::clamp(y, top, bottom - 1) - top) * box.width + x;
                    return std::pair{horizontal[index], empty[index]};
                },
                [&](int y, int amount, Wide zeros) {
                    int r = plane.at(x + box.x, y + box.y).coverage;
                    const int contrast = 4 * ((std::max(0, r - amount) * gain) >> 15);
                    const int clear = int(((std::uint32_t(zeros) << 15) / denominator) >> 1);
                    mask[std::size_t(y) * box.width + x] = r ? std::min(one, contrast + clear) : 0;
                });
        }
    }
};
} // namespace
void Effects::render_edge(const Raster& base, const MaterialSurface& primary, Rect changed) {
    const auto& s = *stroke_.style;
    const int k = int(std::ceil(radius_ - (s.edge_mode ? 1e-8 : 0)));
    const int opacity = fixed(s.opacity);
    const int soft = int(std::ceil(softness_));
    EdgeWindow window;
    Means means;
    Smear smoother;
    Smear::Field samples;
    const auto step = Raster::tile_side;
    // Even pen-up processing of a long drawing uses only a small working
    // window. Neighbourhoods include the adjacent tile on both axes.
    for (int top = changed.y; top < changed.y + changed.height; top += step)
        for (int left = changed.x; left < changed.x + changed.width; left += step) {
            const Rect block{left,
                             top,
                             std::min(step, changed.x + changed.width - left),
                             std::min(step, changed.y + changed.height - top)};
            const auto box = expanded(block, soft, base);
            if (s.edge_mode)
                means.build(primary, box, base, k, opacity);
            else if (k)
                window.build(primary, box, base, k);
            if (soft)
                samples.resize(box.width, box.height);
            auto effect = [&](int x, int y) {
                auto source = primary.at(x, y);
                if (!source.coverage || !k)
                    return source;
                if (s.edge_mode)
                    return vivid(source,
                                 means.mask[std::size_t(y - box.y) * box.width + x - box.x],
                                 s.edge_strength,
                                 s.vividness);
                const auto nearest = window.at(x, y);
                return classic(source, std::sqrt(double(nearest.distance2)), nearest.maximum, x, y, radius_, s);
            };
            if (soft) {
                for (int y = 0; y < box.height; ++y)
                    for (int x = 0; x < box.width; ++x) {
                        const auto i = std::size_t(y) * box.width + x;
                        auto p = effect(x + box.x, y + box.y);
                        auto color = p.color;
                        color.a = std::uint16_t((std::uint32_t(color.a) * p.coverage + one / 2) >> 15);
                        samples.colors[i] = color;
                        samples.mask[i] = 255;
                    }
                smoother.filter(samples, soft, true);
            }
            for (int y = block.y; y < block.y + block.height; ++y) {
                ColorWriter row(base,resolved_,y);
                for (int x = block.x; x < block.x + block.width; ++x) {
                    Coat p;
                    if (soft) {
                        p.color = samples.colors[std::size_t(y - box.y) * box.width + x - box.x];
                        p.coverage = (p.color.a + 1) >> 1;
                        p.color.a = 65535;
                        const auto& clip = stroke_.clip;
                        if (clip.width &&
                            (!clip.contains(x, y) ||
                             (stroke_.stencil &&
                              !stroke_.stencil->pixels[std::size_t(y - clip.y) * clip.width + x - clip.x])))
                            p.coverage = 0;
                    } else
                        p = effect(x, y);
                    row.store(x,p.color,s.blend,p.coverage,opacity,true);
                }
            }
        }
}
} // namespace retas::brush::plot
