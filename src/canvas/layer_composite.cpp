#include "layer_composite.hpp"
#include "process.hpp"
#include "lab_lightness.hpp"
#include "retas/brush/engine.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>

namespace retas::canvas {
namespace {
using B = brush::Composite;
std::optional<Blend> point_op(unsigned index) {
    switch (B(index)) {
    case B::Multiply:
        return Blend::Multiply;
    case B::Screen:
        return Blend::Screen;
    case B::Overlay:
        return Blend::Overlay;
    case B::SoftLight:
        return Blend::SoftLight;
    case B::HardLight:
        return Blend::HardLight;
    case B::Darken:
        return Blend::Darken;
    case B::Lighten:
        return Blend::Lighten;
    case B::Add:
        return Blend::Add;
    case B::Subtract:
        return Blend::Subtract;
    case B::Difference:
        return Blend::Difference;
    case B::Exclusion:
        return Blend::Exclusion;
    case B::Burn:
        return Blend::Burn;
    case B::Dodge:
        return Blend::Dodge;
    case B::LinearBurn:
        return Blend::LinearBurn;
    case B::LinearLight:
        return Blend::LinearLight;
    case B::VividLight:
        return Blend::VividLight;
    case B::PinLight:
        return Blend::PinLight;
    case B::HardMix:
        return Blend::HardMix;
    default:
        return {};
    }
}
int straight(unsigned c, unsigned a) {
    return a ? std::max(0, 255 - int(((255 - c) * 255 + a / 2) / a)) : 0;
}
std::uint8_t byte(float f) {
    return std::uint8_t(std::clamp(int(std::round(f * 255.f)), 0, 255));
}
PreviewPixel attenuate(PreviewPixel p, unsigned amount) {
    auto c = [&](unsigned n) { return std::uint8_t(255 - ((255 - n) * amount + 127) / 255); };
    return {c(p.r), c(p.g), c(p.b), std::uint8_t((p.a * amount + 127) / 255)};
}
// Rank in an axis-aligned unit cell. For a dot touching the edge, subtract
// the four circular segments outside the square. A uniform density then
// measures area, and increasing it never removes an already visible dot.
const auto& dot_rank() {
    static const auto table = [] {
        std::array<double, 4097> values{};
        for (std::size_t i = 0; i < values.size(); ++i) {
            const double q = i / 8192.;
            double area = std::numbers::pi * q;
            if (q > .25)
                area -= 4 * (q * std::acos(.5 / std::sqrt(q)) - .5 * std::sqrt(q - .25));
            values[i] = std::clamp(area, 0., 1.);
        }
        return values;
    }();
    return table;
}
class TonePattern {
    const ScreenTone& tone;
    double c{}, s{}, ox{}, oy{}, coverage{};

public:
    TonePattern(const ScreenTone& t, double dpi, int x, int y) : tone(t) {
        if (!t.enabled)
            return;
        if (!t.valid() || !std::isfinite(dpi) || dpi <= 0 || !std::isfinite(1.e12 / dpi))
            throw std::invalid_argument("layers.invalid_appearance");
        const auto angle = double(t.degrees) * std::numbers::pi / 180.;
        c = std::cos(angle) * t.frequency / dpi;
        s = std::sin(angle) * t.frequency / dpi;
        ox = .5 - double(x) - t.offset[0];
        oy = .5 - double(y) - t.offset[1];
        coverage = t.density / 100.;
    }
    PreviewPixel pixel(PreviewPixel src, int x, int y) const noexcept {
        const auto dx = x + ox, dy = y + oy;
        auto dist = [](double t) { return std::abs(t - std::floor(t) - .5); };
        const auto u = dist(c * dx + s * dy), v = dist(c * dy - s * dx);
        double rank{};
        switch (tone.shape) {
        case ScreenTone::Shape::Dots:
            rank = dot_rank()[std::min(4096u, unsigned((u * u + v * v) * 8192 + .5))];
            break;
        case ScreenTone::Shape::Lines:
            rank = 2 * v;
            break;
        case ScreenTone::Shape::Diamonds: {
            double d = u + v;
            rank = d <= .5 ? 2 * d * d : 1 - 2 * (1 - d) * (1 - d);
            break;
        }
        case ScreenTone::Shape::Crosses: {
            const auto rest = 1 - 2 * std::min(u, v);
            rank = 1 - rest * rest;
            break;
        }
        }
        double threshold = coverage;
        if (tone.source == ScreenTone::Source::Brightness) {
            threshold = 1. - lab_d50::cached_lightness(src.r, src.g, src.b, src.a);
        } else if (tone.source == ScreenTone::Source::Alpha) {
            threshold = src.a / 255.;
            src.a = 255;
        }
        if (threshold < 1. - 1e-12 && rank >= threshold)
            return {};
        const auto black = std::uint8_t(255 - src.a);
        return {black, black, black, src.a};
    }
};
}  // namespace
void keep_alpha(Raster& result, const Raster& original) {
    if (!result.can_edit() || result.depth != original.depth || result.width != original.width ||
        result.height != original.height)
        throw std::invalid_argument("layers.invalid_appearance");
    for (auto i = result.tiles.begin(); i != result.tiles.end();) {
        auto before = original.tiles.find(i->first);
        if (before == original.tiles.end()) {
            i = result.tiles.erase(i);
            continue;
        }
        auto tile = i++;
        if (tile->second == before->second)
            continue;
        const auto x0 = tile->first.x * Raster::tile_side, y0 = tile->first.y * Raster::tile_side;
        auto width = std::min(Raster::tile_side, result.width - x0),
             height = std::min(Raster::tile_side, result.height - y0);
        for (int y = y0; y < y0 + height; ++y) {
            if (result.depth == 32) {
                for (int x = x0; x < x0 + width;) {
                    auto from = original.read_row8(x, y);
                    auto to = result.writable_row8(x, y);
                    int count = std::min({from.count, to.count, x0 + width - x});
                    for (int k = 0; k < count; ++k) {
                        auto pixel = from.at(k);
                        to.a[k] = pixel.a >> 8;
                        if (!pixel.a) {
                            to.r[k] = pixel.r >> 8;
                            to.g[k] = pixel.g >> 8;
                            to.b[k] = pixel.b >> 8;
                        }
                    }
                    x += count;
                }
            } else
                for (int x = x0; x < x0 + width; ++x) {
                    auto was = original.pixel(x, y), now = result.pixel(x, y);
                    if (!was.a)
                        now = was;
                    now.a = was.a;
                    result.set_pixel(x, y, now);
                }
        }
    }
    for (auto& [key, tile] : original.tiles)
        result.tiles.try_emplace(key, tile);
}
Pixel straight_color(PreviewPixel p) noexcept {
    return Pixel::rgba8(straight(p.r, p.a), straight(p.g, p.a), straight(p.b, p.a), p.a);
}
void compose_layer(PreviewImage& back, const PreviewImage& top, const LayerAppearance& s, int x0, int y0,
                   std::stop_token stop, double dpi) {
    const TonePattern tone(s.tone, dpi, x0, y0);
    const auto box = back.bounds();
    if (box != top.bounds())
        throw std::invalid_argument("layers.invalid_appearance");
    const auto op = point_op(s.blend);
    constexpr auto n = work_edge;
    std::array<float, 3 * n> bg{}, fg{}, pixels{};
    std::array<PreviewPixel, n> a, b;
    for (int y = box.y; y < box.y + box.height; ++y) {
        if (stop.stop_requested())
            throw std::runtime_error("fill.cancelled");
        for (int start = box.x; start < box.x + box.width; start += n) {
            const int len = std::min(n, box.x + box.width - start);
            bool overlap = false;
            for (int i = 0; i < len; ++i) {
                const int x = start + i;
                auto& src = a[i];
                auto& dst = b[i];
                src = top.pixel(x, y);
                if (!src.a)
                    continue;
                if (s.tone.enabled) {
                    src = tone.pixel(src, x, y);
                    if (!src.a)
                        continue;
                }
                if (s.mask && s.mask_enabled) {
                    const auto dx = std::int64_t(x) - x0, dy = std::int64_t(y) - y0;
                    if (dx < 0 || dy < 0 || dx >= s.mask->width || dy >= s.mask->height) {
                        src = {};
                        continue;
                    }
                    src = attenuate(src, s.coverage(int(dx), int(dy)));
                    if (!src.a)
                        continue;
                }
                if (s.monochrome) {
                    // Map black to the chosen color and white to white after
                    // composing all visible planes. Restore coverage once.
                    const auto light = lab_d50::cached_lightness(src.r, src.g, src.b, src.a);
                    const auto amount = (1. - light) * (src.a / 255.);
                    auto tint = [&](int shift) {
                        return std::uint8_t(255. - (255u - ((s.tint >> shift) & 255u)) * amount + .5);
                    };
                    src = {tint(16), tint(8), tint(0), src.a};
                }
                dst = back.pixel(x, y);
                if (s.clipped) {
                    if (dst.a) {
                        auto base = straight_color(dst);
                        base.a = 65535;
                        const auto result = brush::composite(base, straight_color(src), B(s.blend), 32768, 32768);
                        back.set_pixel(x, y,
                                       attenuate({std::uint8_t(result.r >> 8), std::uint8_t(result.g >> 8),
                                                  std::uint8_t(result.b >> 8), 255},
                                                 dst.a));
                    }
                    src = {};
                    continue;
                }
                if (!dst.a || !s.blend) {
                    back.set_pixel(x, y, dst.a ? preview_cache_behind(src, dst) : src);
                    continue;
                }
                overlap = true;
                auto unpack = [i](PreviewPixel p, auto& target) {
                    const auto inv = 1.f / p.a;
                    target[i] = std::max(0.f, 1.f - (255 - p.r) * inv);
                    target[i + n] = std::max(0.f, 1.f - (255 - p.g) * inv);
                    target[i + 2 * n] = std::max(0.f, 1.f - (255 - p.b) * inv);
                };
                unpack(src, fg);
                unpack(dst, bg);
                if (!op) {
                    auto full = [](PreviewPixel p) {
                        auto v = straight_color(p);
                        v.a = 65535;
                        return v;
                    };
                    auto v = brush::composite(full(dst), full(src), B(s.blend), 32768, 32768);
                    pixels[i] = v.r / 65535.f;
                    pixels[i + n] = v.g / 65535.f;
                    pixels[i + n * 2] = v.b / 65535.f;
                }
            }
            if (!overlap)
                continue;
            if (op)
                blend(*op, bg, fg, pixels);
            for (int i = 0; i < len; ++i) {
                if (!a[i].a || !b[i].a)
                    continue;
                const float af = a[i].a / 255.f, ab = b[i].a / 255.f, alpha = af + ab * (1.f - af);
                auto channel = [&](int k) {
                    float overlap = pixels[k];
                    // Glow modes apply ink density to the energy term before clipping.
                    if (s.blend == unsigned(B::GlowAdd))
                        overlap = std::min(1.f / af, bg[k] + fg[k]);
                    if (s.blend == unsigned(B::GlowDodge))
                        overlap = (std::min(1.f, bg[k] / std::max(1e-7f, 1.f - af * fg[k])) - bg[k] * (1.f - af)) / af;
                    return byte(1.f - alpha + af * ((1.f - ab) * fg[k] + ab * overlap) + bg[k] * ab * (1.f - af));
                };
                back.set_pixel(start + i, y, {channel(i), channel(i + n), channel(i + 2 * n), byte(alpha)});
            }
        }
    }
}
void interpolate_layer(PreviewImage& back, const PreviewImage& top, unsigned amount, std::stop_token stop,
                       const Raster* mask, bool inverted) {
    auto box = back.bounds();
    if (amount > 100 || top.bounds() != box)
        throw std::invalid_argument("layers.invalid_appearance");
    for (int y = box.y; y < box.y + box.height; ++y) {
        if (stop.stop_requested())
            throw std::runtime_error("fill.cancelled");
        for (int x = box.x; x < box.x + box.width; ++x) {
            auto a = back.pixel(x, y), b = top.pixel(x, y);
            unsigned cover = mask ? mask->pixel(x, y).a / 257 : 255;
            if (mask && inverted)
                cover = 255 - cover;
            const unsigned contribution = cover * amount;
            auto mix = [&](unsigned i, unsigned j) {
                return std::uint8_t(((25500 - contribution) * i + contribution * j + 12750) / 25500);
            };
            back.set_pixel(x, y, {mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), mix(a.a, b.a)});
        }
    }
}
}  // namespace retas::canvas
