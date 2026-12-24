#include "retas/effect_stack.hpp"
#include "parallel.hpp"
#include "lab_lightness.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>
#include <stdexcept>
#if defined(__aarch64__) || defined(__ARM_NEON)
#include <arm_neon.h>
#elif (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
#include <immintrin.h>
#endif

namespace retas::fx {
namespace {
constexpr float pi = std::numbers::pi_v<float>;
constexpr float rad = pi / 180;
unsigned ch(Word value, int i) {
    return (value >> (i * 8)) & 255;
}
unsigned byte(float value) {
    return unsigned(std::clamp(value + .5f, 0.f, 255.f));
}
Word pack(unsigned r, unsigned g, unsigned b, unsigned a) {
    return r | (g << 8) | (b << 16) | (a << 24);
}
Word rgb(float r, float g, float b, unsigned a) {
    return pack(byte(r), byte(g), byte(b), a);
}
unsigned luma(Word w) {
    return (54 * ch(w, 0) + 183 * ch(w, 1) + 19 * ch(w, 2) + 128) >> 8;
}
unsigned light(Word w) {
    return 255 - (255 - luma(w)) * ch(w, 3) / 255;
}
Word mix(Word a, Word b, float t) {
    if (t >= 1)
        return b;
    auto f = [&](unsigned i) { return byte(std::lerp(float(ch(a, i)), float(ch(b, i)), t)); };
    return pack(f(0), f(1), f(2), f(3));
}
Word table_pixel(const Word* m, Word u) {
    return (m[u & 255] & 255) | (m[(u >> 8) & 255] & 0xff00) | (m[(u >> 16) & 255] & 0xff0000) | (u & 0xff000000);
}
#if defined(__aarch64__) || defined(__ARM_NEON)
struct Palette {
    uint8x16x4_t data[3][4];
    explicit Palette(const Word* table) {
        for (int i = 0; i < 16; ++i) {
            auto group = vld4q_u8(reinterpret_cast<const std::uint8_t*>(table + 16 * i));
            for (int c = 0; c < 3; ++c)
                data[c][i / 4].val[i % 4] = group.val[c];
        }
    }
    void apply(const Word* src, Word* out, std::size_t total, const Word* table) const {
        const auto step = vdupq_n_u8(64);
        std::size_t i = 0;
        for (; i + 16 <= total; i += 16) {
            auto lanes = vld4q_u8(reinterpret_cast<const std::uint8_t*>(src + i));
            for (int c = 0; c < 3; ++c) {
                auto index = lanes.val[c];
                auto value = vqtbl4q_u8(data[c][0], index);
                for (int k = 1; k < 4; ++k) {
                    index = vsubq_u8(index, step);
                    value = vqtbx4q_u8(value, data[c][k], index);
                }
                lanes.val[c] = value;
            }
            vst4q_u8(reinterpret_cast<std::uint8_t*>(out + i), lanes);
        }
        for (; i < total; ++i)
            out[i] = table_pixel(table, src[i]);
    }
};
#elif defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__)) && !defined(_MSC_VER)
__attribute__((target("avx2"))) void apply_avx(const Word* src, Word* out, std::size_t n, const Word* m) {
    const auto mask = _mm256_set1_epi32(255);
    std::size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        auto v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(src + i));
        auto lookup = [&](auto s) __attribute__((target("avx2"))) {
            const auto q = _mm256_and_si256(s, mask);
            return _mm256_i32gather_epi32(reinterpret_cast<const int*>(m), q, 4);
        };
        auto r = _mm256_and_si256(lookup(v), mask);
        auto g = _mm256_and_si256(lookup(_mm256_srli_epi32(v, 8)), _mm256_set1_epi32(0xff00));
        auto b = _mm256_and_si256(lookup(_mm256_srli_epi32(v, 16)), _mm256_set1_epi32(0xff0000));
        auto a = _mm256_and_si256(v, _mm256_set1_epi32(-16777216));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(out + i),
                            _mm256_or_si256(_mm256_or_si256(r, g), _mm256_or_si256(b, a)));
    }
    for (; i < n; ++i)
        out[i] = table_pixel(m, src[i]);
}
#endif
struct BoxSum {
    int r{}, g{}, b{}, a{};
    void add(Word w, int sign = 1) {
        int t = int(w >> 24) * sign;
        r += int(w & 255) * t;
        g += int((w >> 8) & 255) * t;
        b += int((w >> 16) & 255) * t;
        a += t;
    }
    Word pixel(int n) const {
        if (!a)
            return 0;
        const auto adjust = a / 2;
        return pack((r + adjust) / a, (g + adjust) / a, (b + adjust) / a, (a + n / 2) / n);
    }
};
void blur(const Pass& step, Grid grid, const Word* src, const Word* original, Word* out, std::stop_token stop) {
    const int w = grid.width, h = grid.height;
    const int radius = int(step.p[0]), n = 2 * radius + 1;
    if (step.p[4]) {
        const bool vertical = step.kind == PassKind::BlurY;
        canvas::parallel_tiles(h, w * h >= 65536, stop, [&](std::size_t row) {
            auto y = int(row);
            for (int x = 0; x < w; ++x) {
                auto at = row * w + x;
                BoxSum weight;
                weight.add(src[at], int(step.table[0]));
                for (int j = 1; j <= radius; ++j) {
                    const auto lo = vertical ? std::size_t(std::max(0, y - j)) * w + x : row * w + std::max(0, x - j);
                    const auto hi =
                        vertical ? std::size_t(std::min(h - 1, y + j)) * w + x : row * w + std::min(w - 1, x + j);
                    weight.add(src[lo], int(step.table[j]));
                    weight.add(src[hi], int(step.table[j]));
                }
                out[at] = mix(original[at], weight.pixel(int(step.p[4])), step.opacity);
            }
        });
        return;
    }
    if (step.kind == PassKind::BlurX) {
        canvas::parallel_tiles(h, w * h >= 65536, stop, [&](std::size_t y) {
            auto base = y * w;
            BoxSum total;
            total.add(src[base], radius + 1);
            for (int i = 1; i <= radius; ++i)
                total.add(src[base + std::min(i, w - 1)]);
            for (int x = 0; x < w; ++x) {
                auto u = total.pixel(n);
                out[base + x] = mix(original[base + x], u, step.opacity);
                total.add(src[base + std::max(0, x - radius)], -1);
                total.add(src[base + std::min(w - 1, x + radius + 1)]);
            }
        });
    } else {
        constexpr int block = 64;
        canvas::parallel_tiles((w + block - 1) / block, w * h >= 65536, stop, [&](std::size_t group) {
            const auto x0 = int(group) * block, count = std::min(block, w - x0);
            std::array<BoxSum, block> sums{};
            for (int i = 0; i <= radius; ++i) {
                const auto* row = src + std::size_t(std::min(i, h - 1)) * w + x0;
                for (int x = 0; x < count; ++x)
                    sums[x].add(row[x], i ? 1 : radius + 1);
            }
            for (int y = 0; y < h; ++y) {
                const auto base = std::size_t(y) * w + x0;
                const auto* prev = src + std::size_t(std::max(0, y - radius)) * w + x0;
                const auto* next = src + std::size_t(std::min(h - 1, y + radius + 1)) * w + x0;
                for (int x = 0; x < count; ++x) {
                    auto u = sums[x].pixel(n);
                    out[base + x] = mix(original[base + x], u, step.opacity);
                    sums[x].add(prev[x], -1);
                    sums[x].add(next[x]);
                }
            }
        });
    }
}
Word scramble(Word x, Word y, Word seed) {
    Word v = x * 0x1f123bb5u + y * 0x5f356495u + seed * 0x9e3779b9u;
    v = (v ^ (v >> 16)) * 0x7feb352du;
    v = (v ^ (v >> 15)) * 0x846ca68bu;
    return v ^ (v >> 16);
}
float value_noise(float x, float y, Word seed) {
    auto ix = Word(std::floor(x)), iy = Word(std::floor(y));
    auto a = x - ix, b = y - iy;
    auto smooth = [](float t) { return t * t * t * (t * (t * 6 - 15) + 10); };
    auto gradient = [&](int u, int v) {
        const auto h = scramble(ix + u, iy + v, seed);
        float s = a - u, t = b - v;
        if (h & 4)
            std::swap(s, t);
        return (h & 1 ? -s : s) + (h & 2 ? -.5f * t : .5f * t);
    };
    return std::lerp(std::lerp(gradient(0, 0), gradient(1, 0), smooth(a)),
                     std::lerp(gradient(0, 1), gradient(1, 1), smooth(a)), smooth(b));
}
Word hue(Word w, const float* p) {
    float r = ch(w, 0) / 255.f, g = ch(w, 1) / 255.f, b = ch(w, 2) / 255.f;
    const auto high = std::max({r, g, b}), low = std::min({r, g, b}), delta = high - low;
    float h = 0, l = (high + low) * .5f;
    const auto s = delta > 0 ? delta / std::max(1e-6f, 1 - std::abs(2 * l - 1)) : 0;
    if (delta > 0)
        h = high == r ? (g - b) / delta : high == g ? 2 + (b - r) / delta : 4 + (r - g) / delta;
    h = std::fmod(h + p[0] / 60.f + 12.f, 6.f);
    l = std::lerp(l, p[2] < 0 ? 0.f : 1.f, std::abs(p[2]) / 100.f);
    const auto c = (1 - std::abs(2 * l - 1)) * std::clamp(s * (1 + p[1] / 100), 0.f, 1.f);
    const auto v = c * (1 - std::abs(std::fmod(h, 2.f) - 1)), m = l - .5f * c;
    switch (int(h)) {
    case 0:
        r = c;
        g = v;
        b = 0;
        break;
    case 1:
        r = v;
        g = c;
        b = 0;
        break;
    case 2:
        r = 0;
        g = c;
        b = v;
        break;
    case 3:
        r = 0;
        g = v;
        b = c;
        break;
    case 4:
        r = v;
        g = 0;
        b = c;
        break;
    default:
        r = c;
        g = 0;
        b = v;
        break;
    }
    return rgb((r + m) * 255, (g + m) * 255, (b + m) * 255, w >> 24);
}
struct Kernel {
    const Word* src;
    int w, h;
    Word tex(int x, int y) const { return src[std::size_t(std::clamp(y, 0, h - 1)) * w + std::clamp(x, 0, w - 1)]; }
    Word tap(float x, float y) const {
        x = std::clamp(x, 0.f, float(w - 1));
        y = std::clamp(y, 0.f, float(h - 1));
        auto i = int(x), j = int(y);
        auto u = x - i, v = y - j;
        if (!u && !v)
            return tex(i, j);
        // Bilinear filtering interpolates premultiplied components.
        const auto c00 = tex(i, j), c10 = tex(i + 1, j), c01 = tex(i, j + 1), c11 = tex(i + 1, j + 1);
        auto channel = [&](unsigned k) {
            auto f = [k](Word c) { return float(ch(c, k) * ch(c, 3)); };
            return std::lerp(std::lerp(f(c00), f(c10), u), std::lerp(f(c01), f(c11), u), v);
        };
        const auto alpha = std::lerp(std::lerp(float(c00 >> 24), float(c10 >> 24), u),
                                     std::lerp(float(c01 >> 24), float(c11 >> 24), u), v);
        if (alpha < .5f)
            return 0;
        return rgb(channel(0) / alpha, channel(1) / alpha, channel(2) / alpha, byte(alpha));
    }
    Word pixel(Op op, const float* p, int x, int y) const {
        auto value = tex(x, y);
        const auto a = value >> 24;
        const float r = ch(value, 0), g = ch(value, 1), b = ch(value, 2);
        const float gray = luma(value);
        const float dx = (x + .5f) / w - .5f, dy = (y + .5f) / h - .5f;
        auto local = [&](int u, int v) { return float(light(tex(x + u, y + v))); };
        auto edge = [&] { return std::hypot(local(1, 0) - local(-1, 0), local(0, 1) - local(0, -1)); };
        switch (op) {
        case Op::Border: {
            if (a == 255)
                return value;
            const float radius = p[0];
            const int n = int(std::ceil(radius));
            float cover = 0.f;
            for (int j = -n; j <= n; ++j)
                for (int i = -n; i <= n; ++i) {
                    const float d2 = float(j * j + i * i);
                    if (d2 > (radius + .5f) * (radius + .5f))
                        continue;
                    const float v = float(tex(x + i, y + j) >> 24);
                    const float q =
                        p[4] ? std::clamp(radius + .5f - std::sqrt(d2), 0.f, 1.f) : float(d2 <= radius * radius);
                    cover = std::max(cover, v * q);
                }
            const float behind = cover * (1 - a / 255.f), total = a + behind;
            if (total <= 0)
                return value;
            return rgb((r * a + p[1] * behind) / total, (g * a + p[2] * behind) / total,
                       (b * a + p[3] * behind) / total, byte(total));
        }
        case Op::Tone: {
            const auto& table = canvas::lab_d50::linear_bytes();
            float intensity = p[4] == 1   ? 1.f - float(canvas::lab_d50::lightness(canvas::lab_d50::y(
                                                    table[ch(value, 0)], table[ch(value, 1)], table[ch(value, 2)])))
                              : p[4] == 2 ? a / 255.f
                                          : p[1] / 100;
            auto cycle = [](float t) { return std::abs(t - std::floor(t) - .5f); };
            float u = cycle(((x + .5f) * p[6] + (y + .5f) * p[7]) / p[5]),
                  v = cycle(((y + .5f) * p[6] - (x + .5f) * p[7]) / p[5]);
            const float d = u + v, rest = 1 - 2 * std::min(u, v);
            const float q = std::round((u * u + v * v) * 8192) / 8192;
            float shape = p[3] == 1   ? v * 2
                          : p[3] == 2 ? (d <= .5f ? 2 * d * d : 1 - 2 * (1 - d) * (1 - d))
                          : p[3] == 3 ? 1 - rest * rest
                                      : q * pi;
            if (p[3] == 0 && q > .25f)
                shape -= 4 * (q * std::acos(.5f / std::sqrt(q)) - .5f * std::sqrt(q - .25f));
            return intensity >= 1 || (intensity > 0 && shape < intensity) ? pack(0, 0, 0, p[4] == 2 ? 255 : a) : 0;
        }
        case Op::Extract: {
            int step = std::max(1, int(std::round(p[0])));
            unsigned m = unsigned(p[5]);
            auto center = local(0, 0);
            float e = std::hypot((m & 4 ? local(step, 0) : center) - (m & 1 ? local(-step, 0) : center),
                                 (m & 8 ? local(0, step) : center) - (m & 2 ? local(0, -step) : center));
            float strength = std::max(0.f, e - p[1]) * p[2] * .01f;
            if (p[3] && light(value) <= p[3])
                strength = 255;
            if (!p[4])
                strength = strength > 0 ? 255 : 0;
            return pack(0, 0, 0, byte(strength));
        }
        case Op::Texture: {
            const float v = 128 + (gray - p[1]) * (p[2] ? -1 : 1) * p[0] * .01f;
            return rgb(v, v, v, a);
        }
        case Op::LayerColor: {
            float k = gray / 255;
            return rgb(std::lerp(p[0], p[3], k), std::lerp(p[1], p[4], k), std::lerp(p[2], p[5], k), a);
        }
        case Op::HSL:
            return hue(value, p);
        case Op::Balance: {
            float l = gray / 255;
            const float gain = p[3] == 1   ? std::max(0.f, 1 - 2 * l)
                               : p[3] == 2 ? 1 - std::abs(2 * l - 1)
                               : p[3] == 3 ? std::max(0.f, 2 * l - 1)
                                           : 1;
            auto adjust = p[4] ? (.2126f * p[0] + .7152f * p[1] + .0722f * p[2]) : 0;
            return rgb(r + (p[0] - adjust) * gain, g + (p[1] - adjust) * gain, b + (p[2] - adjust) * gain, a);
        }
        case Op::Match: {
            float k = p[3] / 100;
            return rgb(r * k + p[0], g * k + p[1], b * k + p[2], a);
        }
        case Op::Grayscale: {
            auto v = (p[0] * r + p[1] * g + p[2] * b) / std::max(1.f, p[0] + p[1] + p[2]);
            return rgb(v, v, v, a);
        }
        case Op::Sepia:
            return rgb(.393f * r + .769f * g + .189f * b, .349f * r + .686f * g + .168f * b,
                       .272f * r + .534f * g + .131f * b, a);
        case Op::Smooth:
        case Op::Jpeg: {
            BoxSum s;
            int n = 0;
            for (int j = -1; j <= 1; ++j)
                for (int i = -1; i <= 1; ++i) {
                    auto t = tex(x + i, y + j);
                    if (std::abs(float(luma(t)) - gray) <= p[0]) {
                        s.add(t);
                        ++n;
                    }
                }
            return s.pixel(n);
        }
        case Op::Median: {
            auto radius = int(p[0]);
            std::array<std::uint32_t, 49> window{};
            unsigned n = 0;
            for (int j = -radius; j <= radius; ++j)
                for (int i = -radius; i <= radius; ++i) {
                    auto v = tex(x + i, y + j);
                    window[n] = (light(v) << 8) | n;
                    ++n;
                }
            auto mid = window.begin() + n / 2;
            std::nth_element(window.begin(), mid, window.begin() + n);
            auto position = int(*mid & 255);
            return tex(x + position % (2 * radius + 1) - radius, y + position / (2 * radius + 1) - radius);
        }
        case Op::Edge: {
            auto e = 255 - edge() * p[0] / 100;
            return rgb(e, e, e, a);
        }
        case Op::Emboss: {
            auto ex = int(std::round(p[6])), ey = int(std::round(p[7]));
            const auto c = 128 + (local(ex, ey) - local(-ex, -ey)) * p[1] / 100;
            return rgb(c, c, c, a);
        }
        case Op::Mosaic: {
            auto n = std::max(1, int(p[0]));
            return tex(x / n * n + n / 2, y / n * n + n / 2);
        }
        case Op::Crystal: {
            auto d = p[0];
            float best = 16 * d * d;
            int px = x, py = y;
            for (int j = -1; j <= 1; ++j)
                for (int i = -1; i <= 1; ++i) {
                    auto u = int(x / d) + i, v = int(y / d) + j;
                    auto k = scramble(u, v, Word(p[1]));
                    auto tx = int((u + float(k & 65535) / 65536) * d), ty = int((v + float(k >> 16) / 65536) * d);
                    float ds = float(tx - x) * (tx - x) + float(ty - y) * (ty - y);
                    if (ds < best) {
                        best = ds;
                        px = tx;
                        py = ty;
                    }
                }
            return tex(px, py);
        }
        case Op::Noise: {
            auto v = scramble(x, y, Word(p[2]));
            auto noise = [&](unsigned c) { return (int(ch(v, p[1] ? 0 : c)) - 128) * p[0] / 100; };
            return rgb(r + noise(0), g + noise(1), b + noise(2), a);
        }
        case Op::Perlin: {
            float k = 1 / p[0], amplitude = 1, total = 0, weight = 0;
            for (int i = 0; i < int(p[1]); ++i) {
                total += value_noise(x * k, y * k, Word(p[3]) + i) * amplitude;
                weight += amplitude;
                amplitude *= .01f * p[2];
                k *= 2;
            }
            auto v = 128 + total * 230 / std::max(1.f, weight);
            return rgb(v, v, v, a);
        }
        case Op::Aberration: {
            const auto ox = int(std::round((p[2] ? 2 * dx : p[6]) * p[0])),
                       oy = int(std::round((p[2] ? 2 * dy : p[7]) * p[0]));
            return (tex(x + ox, y + oy) & 255) | (value & 0xff00ff00u) | (tex(x - ox, y - oy) & 0xff0000);
        }
        case Op::Normal: {
            auto u = (local(-1, 0) - local(1, 0)) * p[0] / 25500, v = (local(0, -1) - local(0, 1)) * p[0] / 25500;
            if (p[1])
                v = -v;
            auto n = 127.5f / std::sqrt(1 + u * u + v * v);
            return rgb(127.5f + n * u, 127.5f + n * v, 127.5f + n, a);
        }
        case Op::Pencil: {
            auto n = 255.f - p[0] * .01f * edge() - (scramble(x, y, 1) & 255) * p[1] * .004f;
            return p[2] ? rgb(n + r - gray, n + g - gray, n + b - gray, a) : rgb(n, n, n, a);
        }
        case Op::Artistic: {
            const auto ink = edge() * p[1] * .01f;
            auto f = [&](float val) {
                auto z = gray + (val - gray) * (1 + p[2] / 100);
                return std::round(z * (p[0] - 1) / 255) * 255 / (p[0] - 1) - ink;
            };
            return rgb(f(r), f(g), f(b), a);
        }
        case Op::Film: {
            const auto k = (1 - (dx * dx + dy * dy) * p[2] * .02f);
            const auto noise = (int(scramble(x, y, 42) & 255) - 128) * p[1] * .01f;
            auto f = [&](float c, float tint) { return k * std::lerp(c, tint + gray * .65f, p[0] / 100) + noise; };
            return rgb(f(r, 67), f(g, 41), f(b, 22), a);
        }
        case Op::Motion:
        case Op::Lens:
        case Op::Radial:
        case Op::Spin: {
            auto samples = std::clamp(int(p[5]), 5, 63);
            BoxSum sum;
            for (int i = 0; i < samples; ++i) {
                float t = float(i) / (samples - 1) - .5f;
                float tx = float(x), ty = float(y);
                if (op == Op::Motion) {
                    auto d = (t + p[2] * .005f) * p[0];
                    tx += p[6] * d;
                    ty += p[7] * d;
                } else if (op == Op::Lens) {
                    const float theta = 2.39996323f * i + p[3] * rad;
                    float sector = 2 * pi / p[2];
                    auto factor = std::cos(.5f * sector) / std::cos(std::remainder(theta - p[3] * rad, sector));
                    auto d = p[0] * std::sqrt(float(i) / samples) * std::lerp(factor, 1.f, p[4] / 100);
                    tx += std::cos(theta) * d;
                    ty += std::sin(theta) * d;
                } else {
                    const auto ox = x - w * p[1] * .01f, oy = y - h * p[2] * .01f;
                    if (op == Op::Radial) {
                        tx -= ox * (t + .5f) * p[0] * .01f;
                        ty -= oy * (t + .5f) * p[0] * .01f;
                    } else {
                        auto theta = t * p[0] * rad;
                        tx += (std::cos(theta) - 1) * ox - std::sin(theta) * oy;
                        ty += std::sin(theta) * ox + (std::cos(theta) - 1) * oy;
                    }
                }
                auto u = tex(int(std::round(tx)), int(std::round(ty)));
                sum.add(u);
            }
            auto q = sum.pixel(samples);
            if (op == Op::Lens) {
                float k = 1 + p[1] * .01f * std::max(0.f, (float(luma(q)) - 128) / 127);
                return rgb(ch(q, 0) * k, ch(q, 1) * k, ch(q, 2) * k, q >> 24);
            }
            return q;
        }
        default:
            break;
        }
        // Geometric operators evaluate an inverse map at pixel centres.
        const float scale = std::min(w, h) * .5f;
        auto center = [&](int i) {
            return std::array<float, 2>{x + .5f - w * p[i] / 100, y + .5f - h * p[i + 1] / 100};
        };
        switch (op) {
        case Op::Pinch:
        case Op::Fisheye:
        case Op::Twirl: {
            const auto [ox, oy] = center(2);
            auto u = std::hypot(ox, oy) / (scale * p[1] * .01f);
            if (u >= 1)
                return value;
            if (op == Op::Twirl) {
                const auto theta = -p[0] * rad * (1 - u) * (1 - u);
                return tap(x + (std::cos(theta) - 1) * ox - std::sin(theta) * oy,
                           y + std::sin(theta) * ox + (std::cos(theta) - 1) * oy);
            }
            const float mag =
                op == Op::Pinch ? std::pow(std::max(u, .0001f), p[0] * .01f) : 1 / (1 + p[0] * .01f * (1 - u * u));
            return tap(x + ox * (mag - 1), y + oy * (mag - 1));
        }
        case Op::Ripple: {
            const auto [ox, oy] = center(2);
            float radius = std::hypot(ox, oy);
            auto k = std::sin(radius * 2 * pi / p[1] + p[4] * rad) * p[0] / std::max(.01f, radius);
            return tap(x + ox * k, y + oy * k);
        }
        case Op::Surface:
            return tap(x - p[0] * .01f * std::cos(dy * pi) * scale, y - p[1] * .01f * std::cos(dx * pi) * scale);
        case Op::Panorama: {
            auto f = .5f / std::tan(p[0] * rad * .5f);
            auto phi = p[2] * rad;
            float t = f * std::cos(phi) - dy * std::sin(phi);
            float u = std::atan2(dx, t) / (2 * pi) + p[1] / 360 + .5f;
            float v = std::atan2(dy * std::cos(phi) + f * std::sin(phi), std::hypot(dx, t)) / pi + .5f;
            return tap((u - std::floor(u)) * w - .5f, v * h - .5f);
        }
        case Op::Geometric: {
            const auto [ox, oy] = center(1);
            float t = (ox * ox + oy * oy) / (scale * scale) * p[0] * .01f;
            return tap(x + ox * t, y + oy * t);
        }
        case Op::Polar: {
            if (p[0]) {
                auto theta = dx * 2 * pi + p[1] * rad;
                return tap((.5f + (dy + .5f) * .5f * std::cos(theta)) * w - .5f,
                           (.5f + (dy + .5f) * .5f * std::sin(theta)) * h - .5f);
            }
            auto u = std::atan2(dy, dx) / (2 * pi) + .5f - p[1] / 360;
            return tap((u - std::floor(u)) * w - .5f, std::hypot(dx, dy) * 2 * h - .5f);
        }
        case Op::Zigzag: {
            float len = std::hypot(dx, dy), u = len * 200 / p[2];
            if (u >= 1)
                return value;
            auto theta = p[0] * .01f * std::sin(2 * pi * u * p[1]) * (1 - u);
            return tap(x + scale * dy * theta, y - scale * dx * theta);
        }
        case Op::Wave: {
            auto k = p[0] * std::sin((p[6] * x + p[7] * y) * 2 * pi / p[1] + p[2] * rad);
            return tap(x - p[7] * k, y + p[6] * k);
        }
        default:
            throw std::invalid_argument("fx.invalid");
        }
    }
};
}  // namespace
void run_pass(const Pass& step, Grid grid, std::span<const Word> src, std::span<const Word> original,
              std::span<Word> dst, std::stop_token stop) {
    const auto count = grid.count();
    if (src.size() != count || original.size() != count || dst.size() != count || src.data() == dst.data() ||
        original.data() == dst.data())
        throw std::invalid_argument("fx.invalid");
    const auto width = grid.width, height = grid.height;
    if (step.kind == PassKind::BlurX || step.kind == PassKind::BlurY) {
        blur(step, grid, src.data(), original.data(), dst.data(), stop);
        return;
    }
    if (step.kind == PassKind::Table) {
        auto* table = step.table.data();
#if defined(__aarch64__) || defined(__ARM_NEON)
        Palette palette(table);
#elif defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__)) && !defined(_MSC_VER)
        static const bool avx2 = __builtin_cpu_supports("avx2");
#endif
        constexpr std::size_t batch = 32768;
        canvas::parallel_tiles((count + batch - 1) / batch, count >= 2 * batch, stop, [&](std::size_t group) {
            auto i = group * batch, n = std::min(batch, count - i);
#if defined(__aarch64__) || defined(__ARM_NEON)
            palette.apply(src.data() + i, dst.data() + i, n, table);
#else
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__)) && !defined(_MSC_VER)
            if(avx2)return apply_avx(src.data()+i,dst.data()+i,n,table);
#endif
            for(auto j=i;j<i+n;++j)dst[j]=table_pixel(table,src[j]);
#endif
        });
        return;
    }
    const Kernel kernel{src.data(), width, height};
    const auto& p = step.p;
    const bool vertical = step.kind == PassKind::MinimumY || step.kind == PassKind::MaximumY;
    const bool greater = step.kind == PassKind::MaximumX || step.kind == PassKind::MaximumY;
    canvas::parallel_tiles(height, count >= 32768, stop, [&](std::size_t y) {
        for (int x = 0; x < width; ++x) {
            auto i = y * width + x;
            const auto backing = original[i], current = src[i];
            Word out{};
            switch (step.kind) {
            case PassKind::Pixel:
                out = kernel.pixel(step.op, p.data(), x, int(y));
                break;
            case PassKind::LumaTable:
                out = (step.table[luma(current)] & 0xffffff) | (current & 0xff000000u);
                break;
            case PassKind::Detail: {
                auto channel = [&](int k) {
                    auto diff = int(ch(backing, k)) - int(ch(current, k));
                    if (step.op == Op::HighPass)
                        return byte(128.f + diff);
                    if (std::abs(diff) < p[2])
                        return ch(backing, k);
                    return byte(ch(backing, k) + diff * p[1] * .01f);
                };
                out = pack(channel(0), channel(1), channel(2), backing >> 24);
                break;
            }
            case PassKind::MinimumX:
            case PassKind::MinimumY:
            case PassKind::MaximumX:
            case PassKind::MaximumY: {
                if (step.op == Op::Watercolor) {
                    unsigned coverage = current >> 24;
                    for (int k = 1; k <= int(p[0]); ++k) {
                        const int dx = vertical ? 0 : k, dy = vertical ? k : 0;
                        const unsigned a = kernel.tex(x - dx, int(y) - dy) >> 24;
                        const unsigned b = kernel.tex(x + dx, int(y) + dy) >> 24;
                        coverage = std::min(coverage, std::min(a, b) + step.table[k]);
                    }
                    if (!vertical)
                        out = coverage << 24;
                    else {
                        auto alpha = backing >> 24;
                        auto dark = 1 - std::max(0.f, (float(alpha) - float(coverage)) / 255) * p[1] * p[2] * .0001f;
                        out = rgb(ch(backing, 0) * dark, ch(backing, 1) * dark, ch(backing, 2) * dark, alpha);
                    }
                    break;
                }
                out = current;
                auto best = light(out);
                int radius = int(p[0]);
                for (int k = -radius; k <= radius; ++k) {
                    auto sample = kernel.tex(x + (vertical ? 0 : k), int(y) + (vertical ? k : 0));
                    auto level = light(sample);
                    if (greater ? level > best : level < best) {
                        best = level;
                        out = sample;
                    }
                }
                if (step.op == Op::Dust && vertical && std::abs(int(light(backing)) - int(best)) < p[1])
                    out = backing;
                break;
            }
            default:
                throw std::invalid_argument("fx.invalid");
            }
            dst[i] = mix(backing, out, step.opacity);
        }
    });
}
}  // namespace retas::fx
