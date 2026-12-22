#include "retas/brush/csp_path.hpp"
#include "plot.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>
#include <numeric>
#include <stdexcept>

namespace retas::brush {
MaskLevels::MaskLevels(const Mask& source) {
    int w = source.width, h = source.height;
    if (w < 1 || h < 1 || source.pixels.size() != std::size_t(w) * h)
        throw std::invalid_argument("Invalid brush mask");
    std::span<const std::uint8_t> pixels = source.pixels;
    const auto channels = source.color_channels();
    std::span<const std::uint8_t> tones = source.tones;
    if (w > 3 && h > 3) {
        // The short PatternImage chain drops an unmatched final column/row
        // at each step. Each level uses the already truncated previous one.
        for (auto& level : reduced) {
            level.width = w / 2;
            level.height = h / 2;
            level.pixels.resize(std::size_t(level.width) * level.height);
            auto* out = level.pixels.data();
            for (int y = 0; y < level.height; ++y) {
                const auto* upper = pixels.data() + std::size_t(2 * y) * w;
                const auto* lower = upper + w;
                for (int x = 0; x < level.width; ++x)
                    *out++ = std::uint8_t((upper[2 * x] + upper[2 * x + 1] + lower[2 * x] + lower[2 * x + 1]) >> 2);
            }
            if (channels) {
                level.tones.resize(level.pixels.size() * channels, 255);
                for (int y = 0; y < level.height; ++y)
                    for (int x = 0; x < level.width; ++x) {
                        const auto out = std::size_t(y) * level.width + x;
                        if (!level.pixels[out])
                            continue;
                        const auto a = std::size_t(2 * y) * w + 2 * x;
                        const std::array corners{a, a + 1, a + w, a + w + 1};
                        for (unsigned c = 0; c < channels; ++c) {
                            unsigned sum{}, valid{};
                            for (auto i : corners)
                                if (pixels[i]) {
                                    sum += tones[i * channels + c];
                                    ++valid;
                                }
                            level.tones[out * channels + c] = std::uint8_t(sum / valid);
                        }
                    }
                tones = level.tones;
            }
            pixels = level.pixels;
            w = level.width;
            h = level.height;
            ++count;
        }
    }
    mean = int(std::accumulate(pixels.begin(), pixels.end(), std::uint64_t{}) / pixels.size());
}
namespace plot {
namespace {
constexpr int Q = one;
constexpr double rad = std::numbers::pi / 180.;
int q15(int sample) {
    return (sample * 257 + 1) >> 1;
}
std::uint64_t coefficient(double value) {
    if (!std::isfinite(value) || !(value >= -0x1p63 && value < 0x1p63))
        throw std::invalid_argument("Invalid brush transform");
    return std::uint64_t(std::int64_t(value));
}
int periodic(std::uint64_t position, int size) {
    const auto index = std::bit_cast<std::int32_t>(std::uint32_t(position >> 32)) % size;
    return index < 0 ? index + size : index;
}
}  // namespace
void Sequence::start(const Style& style, std::uint32_t& seed) {
    order_.clear();
    const auto n = style.tips.size();
    if (n < 2 || style.pattern_order != 5)
        return;
    order_.resize(n);
    std::iota(order_.begin(), order_.end(), 0u);
    // Random single-pass order draws from the full set on every swap.
    for (auto& value : order_) {
        const auto j = std::size_t(csp504::random_fraction(seed) * n + 1e-8);
        std::swap(value, order_.at(j));
    }
}
std::optional<TipChoice> Sequence::next(const Style& style, std::size_t& cursor, std::uint32_t& seed) const {
    const auto n = style.tips.size(), m = std::size_t(style.pattern_order);
    if (!n || ((m == 4 || m == 5) && cursor >= n))
        return {};
    std::size_t id = 0;
    bool reverse = false;
    if (n > 1)
        switch (m) {
        case 0:
            id = cursor % n;
            break;
        case 1: {
            const auto p = cursor % (2 * n - 2);
            reverse = p >= n - 1;
            id = reverse ? 2 * n - 2 - p : p;
            break;
        }
        case 2:
            id = std::min(cursor, n - 1);
            break;
        case 3:
            id = std::size_t(csp504::random_fraction(seed) * n + 1e-8);
            break;
        case 4:
            id = cursor;
            break;
        case 5:
            id = order_.at(cursor);
            break;
        }
    auto flip = [&](unsigned option) {
        return option == 1 || (option == 2 && csp504::random_fraction(seed) < .5) || (option == 3 && reverse);
    };
    ++cursor;
    return TipChoice{id, flip(style.mirror_x), flip(style.mirror_y)};
}
Pattern::Pattern(const Mask& source)
    : source_(source), levels_(source.levels ? source.levels : std::make_shared<MaskLevels>(source)) {
}
Bitmap Pattern::at_scale(double fraction) const {
    for (auto i = levels_->count; i > 0; --i) {
        if (fraction <= std::ldexp(1., -int(i))) {
            const auto& l = levels_->reduced[i - 1];
            return {l.width, l.height, l.pixels, i, l.tones};
        }
    }
    return {source_.width, source_.height, source_.pixels, 0, source_.tones};
}
Bitmap Pattern::tip(double radius, int mode) const {
    return at_scale(mode < 2 ? 1. : (mode == 3 ? radius : 2 * radius) / std::max(source_.width, source_.height));
}
int fixed(double value) {
    return int(std::clamp(value, 0., 1.) * Q + .50000001);
}
Rotation rotation(double degrees) {
    static const auto angles = [] {
        std::array<Rotation, 360> table{};
        for (unsigned i = 0; i < table.size(); ++i)
            table[i] = {std::cos(i * rad), std::sin(i * rad)};
        table[0] = {1, 0};
        table[90] = {0, 1};
        table[180] = {-1, 0};
        table[270] = {0, -1};
        return table;
    }();
    auto at = int(std::fmod(degrees, 360.) + std::copysign(.50000001, degrees));
    return angles[unsigned((at + 360) % 360)];
}
Paper::Paper(const Style& style)
    : pattern_(*style.paper), view_(pattern_.at_scale(style.texture_scale)), interpolate_(style.texture_scale > 1),
      stress_(style.texture_stress), mode_(style.texture_mode) {
    const auto angle = -std::fmod(style.texture_angle, 360.) * rad;
    const double factor = std::ldexp(1., 32 - int(view_.level)) / style.texture_scale;
    c_ = coefficient(std::cos(angle) * factor);
    s_ = coefficient(std::sin(angle) * factor);
    const auto tone = [&](int sample) { return q15(style.texture_reverse ? sample : 255 - sample); };
    mean_ = tone(pattern_.mean());
    const double b = std::clamp(style.texture_reverse ? style.texture_brightness : -style.texture_brightness, -1., 1.);
    const double c = std::clamp(style.texture_contrast, -1., 1.);
    double x0 = 0, x1 = 1, y0 = 0, y1 = 1;
    if (c >= 0) {
        x0 = (b + c) / 2;
        x1 = 1 + (b - c) / 2;
    } else {
        y0 = -(b + c) / 2;
        y1 = 1 + (c - b) / 2;
    }
    const auto k = x1 > x0 ? (y1 - y0) / (x1 - x0) : 1.;
    if (c >= 0) {
        if (x0 < 0) {
            y0 -= x0 * k;
            x0 = 0;
        }
        if (x1 > 1) {
            x1 = 1;
            y1 = y0 + (1 - x0) * k;
        }
    } else if (k > 1e-8) {
        if (y0 < 0) {
            x0 = -y0 / k;
            y0 = 0;
        }
        if (y1 > 1) {
            x1 = 1 - (1 - y1) / k;
            y1 = 1;
        }
    }
    const auto lo = fixed(x0), hi = fixed(x1), start = fixed(y0), end = fixed(y1);
    const auto slope = std::int64_t(std::clamp(k * Q + .50000001, 0., double(INT32_MAX)));
    for (int i = 0; i < 256; ++i) {
        const auto t = tone(i);
        tone_[i] = t <= lo   ? start
                   : t >= hi ? end
                             : int(std::min<std::int64_t>(end, start + ((slope * (t - lo)) >> 15)));
    }
}
int Paper::sample(int x, int y) const {
    const auto u = c_ * std::uint64_t(x) - s_ * std::uint64_t(y);
    const auto v = c_ * std::uint64_t(y) + s_ * std::uint64_t(x);
    const auto i = periodic(u, view_.width), j = periodic(v, view_.height);
    const auto a = view_.at(i, j);
    if (!interpolate_)
        return tone_[a];
    const auto ix = i + 1 == view_.width ? 0 : i + 1;
    const auto iy = j + 1 == view_.height ? 0 : j + 1;
    const int fx = int((u >> 24) & 255), fy = int((v >> 24) & 255);
    const int upper = a * (256 - fx) + view_.at(ix, j) * fx;
    const int lower = view_.at(i, iy) * (256 - fx) + view_.at(ix, iy) * fx;
    return tone_[(upper * (256 - fy) + lower * fy) >> 16];
}
int Paper::intensity(double density) const {
    return int(std::clamp(density, 0., 1.) * (stress_ || mode_ == 9 ? 10 : 1) * 1024);
}
int texture_mode(int mode, int a, int t, int d, int limit, bool stress, int mean) {
    const int v = stress ? std::clamp(mean + (((t - mean) * d) >> 10), 0, Q) : (d * t) >> 10;
    int result = a;
    switch (mode) {
    case 0:
        result = int(std::int64_t(a) * (Q + (stress ? mean : Q / 2) - v) >> 15);
        break;
    case 1:
        result = (a * (Q - v)) >> 15;
        break;
    case 2:
        result = a - (stress ? limit * v >> 15 : v);
        break;
    case 3:
        result = std::min(a, stress ? limit * (Q - v) >> 15 : Q - v);
        break;
    case 4:
        result = stress ? Q / 2 + (((a - Q / 2) * d) >> 10) - ((limit * v) >> 15) : (((d + 1024) * a) >> 10) - v;
        break;
    case 5:
        result = a < Q / 2 ? (2 * (Q - v) * a + Q / 2) >> 15 : 2 * ((Q - v) + a - (((Q - v) * a + Q / 2) >> 15)) - Q;
        break;
    case 6:
        result = v < a ? Q : v < 1 ? 0 : (a << 15) / v;
        break;
    case 7:
        result = a < v ? 0 : (a == Q || v == Q) ? Q : Q - (Q * Q - (a << 15)) / (Q - v);
        break;
    case 8:
        result = 2 * a - v;
        break;
    case 9:
        result = std::min(limit, ((d * a) >> 10) - ((limit * (Q - t)) >> 15));
        break;
    }
    return std::clamp(result, 0, Q);
}
int Paper::apply(int a, int d, int limit, int x, int y) const {
    return texture_mode(mode_, a, sample(x, y), d, limit, stress_, mean_);
}
void TipSample::add(const Bitmap& image, std::size_t index) {
    const auto a = image.pixels[index];
    if (!a)
        return;
    alpha += a;
    ++count;
    if (image.channels() == 1)
        red += image.tones[index];
    else {
        red += image.tones[index * 3];
        green += image.tones[index * 3 + 1];
        blue += image.tones[index * 3 + 2];
    }
}
std::uint16_t TipSample::resolve(const TipColors& destination, unsigned channels, unsigned samples, int flow,
                                 std::size_t at) const {
    if (!count)
        return 0;
    const auto amount = unsigned(flow) * alpha / (255 * samples);
    const auto r = red / count, g = green / count, b = blue / count;
    if (!destination.record.empty()) {
        auto* tone = destination.record.data() + at * channels;
        tone[0] = std::uint8_t(r);
        if (channels == 3) {
            tone[1] = std::uint8_t(g);
            tone[2] = std::uint8_t(b);
        }
        return std::uint16_t(amount);
    }
    if (destination.output.empty()) {
        if (channels == 1) {
            // Single-sample gray uses one truncation, whereas the four
            // taps first quantize their alpha coverage independently.
            if (samples == 1)
                return std::uint16_t(unsigned(flow) * alpha * (255 - r) / 65025);
            return std::uint16_t(amount * (255 - r) / 255);
        }
        constexpr std::uint64_t white = 255u * (4936 + 9687 + 1891);
        const auto dark = white - 4936 * r - 9687 * g - 1891 * b;
        return std::uint16_t(amount * dark / white);
    }
    destination.shade(at, channels, r, g, b);
    return std::uint16_t(amount);
}
void TipColors::shade(std::size_t at, unsigned channels, unsigned r, unsigned g, unsigned b) const {
    Pixel color;
    if (channels == 3)
        color = Pixel::rgba8(r, g, b);
    else {
        auto weight = unsigned(q15(int(r)));
        auto left = unsigned(one) - weight;
        if (space && space->perceptual()) {
            auto q = space->blend(primary, secondary, left, weight);
            color = Pixel::rgba8(q.r >> 8, q.g >> 8, q.b >> 8);
        } else {
            auto part = [&](std::uint16_t a, std::uint16_t b) {
                return ((a >> 8) * left + (b >> 8) * weight + one / 2) >> 15;
            };
            color =
                Pixel::rgba8(part(primary.r, secondary.r), part(primary.g, secondary.g), part(primary.b, secondary.b));
        }
    }
    color.a = primary.a;
    output[at] = color;
}
void BitmapDab::row(int x, int y, std::span<std::uint16_t> weights, int flow, TipColors colors) const {
    // Coordinates are in source texels. Each half-step is quantized once.
    // All tiles start from the same scanline origin so cutting at x=256
    // cannot change the sampling phase or a clipped edge.
    const double phase = aa ? 0. : .5;
    const auto [c, s] = axes;
    const auto half = aa ? Q / 2 : Q;
    const auto du = coefficient(half * c * u_step);
    const auto dv = coefficient(-half * s * v_step);
    const auto row_offset = y + phase - cy;
    const auto anchor = std::max(0., std::floor(cx - std::abs(c) * image.width / (2 * std::abs(u_step)) -
                                                std::abs(s) * image.height / (2 * std::abs(v_step))));
    const auto dx = anchor + phase - cx;
    const auto advance = std::uint64_t(x - int(anchor)) * (aa ? 2 : 1);
    auto u = coefficient(Q * (image.width * .5 + (dx * c + row_offset * s) * u_step)) + du * advance;
    auto v = coefficient(Q * (image.height * .5 + (row_offset * c - dx * s) * v_step)) + dv * advance;
    auto u1 = u + coefficient(Q / 2 * s * u_step);
    auto v1 = v + coefficient(Q / 2 * c * v_step);
    if (!image.tones.empty() && !colors.alpha_only) {
        if (!colors.output.empty() && colors.output.size() != weights.size())
            throw std::invalid_argument("Mismatched tip row");
        const auto channels = image.channels();
        if (!colors.record.empty() && colors.record.size() != weights.size() * channels)
            throw std::invalid_argument("Mismatched recorded tip row");
        for (std::size_t k = 0; k < weights.size(); ++k) {
            TipSample sample;
            auto take = [&](std::uint64_t i, std::uint64_t j) {
                const auto ix = i >> 15, iy = j >> 15;
                if (ix < unsigned(image.width) && iy < unsigned(image.height))
                    sample.add(image, std::size_t(iy) * image.width + ix);
            };
            take(u, v);
            if (aa) {
                take(u + du, v + dv);
                take(u1, v1);
                take(u1 + du, v1 + dv);
            }
            weights[k] = sample.resolve(colors, channels, aa ? 4 : 1, flow, k);
            u += du * (aa ? 2 : 1);
            v += dv * (aa ? 2 : 1);
            u1 += 2 * du;
            v1 += 2 * dv;
        }
        return;
    }
    const auto tap = [&](std::uint64_t i, std::uint64_t j) {
        const auto ix = i >> 15, iy = j >> 15;
        return ix < unsigned(image.width) && iy < unsigned(image.height) ? image.at(int(ix), int(iy)) : 0;
    };
    if (!aa) {
        for (auto& weight : weights) {
            weight = std::uint16_t((flow * tap(u, v)) / 255);
            u += du;
            v += dv;
        }
        return;
    }
    for (auto& weight : weights) {
        const auto sum = tap(u, v) + tap(u + du, v + dv) + tap(u1, v1) + tap(u1 + du, v1 + dv);
        weight = std::uint16_t((flow * sum) / 1020);
        u += 2 * du;
        v += 2 * dv;
        u1 += 2 * du;
        v1 += 2 * dv;
    }
}
}  // namespace plot
}  // namespace retas::brush
