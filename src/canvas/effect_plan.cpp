#include "effect_analysis.hpp"
#include "parallel.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <numbers>

namespace retas::fx {
namespace {
int clamp8(float x) {
    return int(std::clamp(x + .5f, 0.f, 255.f));
}
float chan(Word v, int index) {
    return float((v >> (8 * index)) & 255);
}
Word pack(int r, int g, int b) {
    return Word(r) | (Word(g) << 8) | (Word(b) << 16) | 0xff000000u;
}
Word ramp(std::span<const Stop> stops, float at, bool smooth) {
    auto it = std::ranges::upper_bound(stops, at, {}, &Stop::position);
    if (it == stops.end())
        return stops.back().color;
    if (it == stops.begin())
        return stops.front().color;
    auto k = std::size_t(it - stops.begin());
    const auto& l = stops[k - 1];
    const auto& r = stops[k];
    float span = r.position - l.position;
    const auto t = (at - l.position) / span;
    Word rgb = 0;
    for (int c = 0; c < 3; ++c) {
        auto a = chan(l.color, c), b = chan(r.color, c);
        auto result = std::lerp(a, b, t);
        if (smooth && stops.size() > 2) {
            auto slope = [&](std::size_t n) {
                const auto& left = stops[n ? n - 1 : 0];
                const auto& right = stops[std::min(n + 1, stops.size() - 1)];
                return (chan(right.color, c) - chan(left.color, c)) / (right.position - left.position);
            };
            result = a + (b - a) * t * t * (3 - 2 * t) + span * t * (1 - t) * ((1 - t) * slope(k - 1) - t * slope(k));
        }
        rgb |= Word(clamp8(result)) << (8 * c);
    }
    return rgb;
}
void lookup(Pass& step, const Node& n, const Statistics* stats) {
    auto& v = n.p;
    std::array<float, 3> lo{}, hi{255, 255, 255};
    if (n.op == Op::AutoLevels && stats) {
        const auto& histogram = stats->histogram;
        auto threshold = std::size_t(stats->count * double(v[0]) * .01);
        for (int k = 0; k < 3; ++k) {
            auto trim = [&](int i, int delta) {
                std::size_t total = 0;
                while (i >= 0 && i < 256 && (total += histogram[k][i]) <= threshold)
                    i += delta;
                return i;
            };
            auto a = trim(0, 1), b = trim(255, -1);
            if (b > a) {
                lo[k] = float(a);
                hi[k] = float(b);
            }
        }
    }
    for (int x = 0; x < 256; ++x) {
        auto channel = [&](int c) {
            float f = float(x);
            switch (n.op) {
            case Op::Brightness: {
                auto gain = (100.f + v[1]) / std::max(1.f, 100.f - v[1]);
                f = (f - 127.5f) * gain + 127.5f + 2.55f * v[0];
                break;
            }
            case Op::Exposure:
                f = 255 * std::pow(f / 255 * std::exp2(v[0]), 1 / v[1]);
                break;
            case Op::Levels:
                if (!v[5] || int(v[5]) == c + 1)
                    f = std::lerp(v[3], v[4], std::pow(std::clamp((f - v[0]) / (v[1] - v[0]), 0.f, 1.f), 1 / v[2]));
                break;
            case Op::AutoLevels:
                f = (f - lo[c]) * 255 / (hi[c] - lo[c]);
                break;
            case Op::Curve:
                if (!v[0] || int(v[0]) == c + 1)
                    f = chan(ramp(n.stops, f / 255, true), 2 - c);
                break;
            case Op::Posterize: {
                const auto m = std::max(1.f, v[0] - 1);
                f = std::round(f * m / 255) * 255 / m;
                break;
            }
            case Op::Invert:
                f = 255 - f;
                break;
            case Op::Threshold:
                f = f >= v[0] ? 255 : 0;
                break;
            case Op::Gradient:
                f = chan(ramp(n.stops, v[0] ? 1 - f / 255 : f / 255, false), 2 - c);
                break;
            default:
                break;
            }
            return clamp8(step.kind == PassKind::Table ? std::lerp(float(x), std::clamp(f, 0.f, 255.f), n.opacity) : f);
        };
        step.table[x] = pack(channel(0), channel(1), channel(2));
    }
    if (step.kind == PassKind::Table)
        step.opacity = 1;
}
}  // namespace
Statistics analyze(std::span<const std::uint8_t> rgba) {
    if (rgba.size() % 4)
        throw std::invalid_argument("fx.invalid");
    constexpr std::size_t slice = 512 * 1024;
    std::vector<Statistics> partial((rgba.size() + slice - 1) / slice);
    canvas::parallel_tiles(partial.size(), true, {}, [&](std::size_t batch) {
        auto& h = partial[batch];
        auto stop = std::min((batch + 1) * slice, rgba.size());
        for (auto i = batch * slice; i < stop; i += 4)
            if (rgba[i + 3]) {
                ++h.histogram[0][rgba[i]];
                ++h.histogram[1][rgba[i + 1]];
                ++h.histogram[2][rgba[i + 2]];
                ++h.count;
            }
    });
    Statistics out;
    for (auto& h : partial) {
        out.count += h.count;
        for (int c = 0; c < 3; ++c)
            for (unsigned i = 0; i < 256; ++i)
                out.histogram[c][i] += h.histogram[c][i];
    }
    for (int c = 0; c < 3; ++c)
        for (unsigned i = 1; i < 256; ++i)
            out.sum[c] += out.histogram[c][i] * i;
    return out;
}
Plan prepare(Grid grid, const Stack& stack, std::span<const Word> source) {
    const auto size = grid.count();
    if (!source.empty() && size != source.size())
        throw std::invalid_argument("fx.invalid");
    if (!source.empty() && std::ranges::any_of(stack.nodes, [](auto& n) {
            return n.enabled && n.opacity && (n.op == Op::AutoLevels || n.op == Op::Match);
        })) {
        const auto stats = analyze({reinterpret_cast<const std::uint8_t*>(source.data()), source.size_bytes()});
        return prepare(grid, stack, &stats);
    }
    return prepare(grid, stack, nullptr);
}
Plan prepare(Grid grid, const Stack& stack, const Statistics* stats) {
    (void)grid.count();
    validate(stack);
    Plan prepared;
    prepared.grid = grid;
    unsigned last = 0;
    for (auto& n : stack.nodes) {
        const auto origin = last;
        auto emit = [&](PassKind kind) -> Pass& {
            auto& pass = prepared.steps.emplace_back();
            pass.kind = kind;
            pass.op = n.op;
            pass.node_index = unsigned(prepared.outputs.size());
            pass.input = last;
            pass.base = origin;
            pass.output = 1;
            while (pass.output == last || pass.output == origin)
                ++pass.output;
            prepared.slots = std::max(prepared.slots, pass.output + 1);
            last = pass.output;
            pass.p = n.p;
            return pass;
        };
        auto distance = [&](float value) { return std::min(1024.f, float(grid.scale * value)); };
        if (n.enabled && n.opacity > 0) {
            auto& p = n.p;
            switch (n.op) {
            case Op::Brightness:
            case Op::Levels:
            case Op::Curve:
            case Op::Exposure:
            case Op::Posterize:
            case Op::Invert:
            case Op::AutoLevels:
                lookup(emit(PassKind::Table), n, stats);
                break;
            case Op::Threshold:
            case Op::Gradient: {
                auto& item = emit(PassKind::LumaTable);
                lookup(item, n, stats);
                item.opacity = n.opacity;
                break;
            }
            case Op::Gaussian:
            case Op::Blur:
            case Op::SoftBlur:
            case Op::Box:
            case Op::Sharpen:
            case Op::SharpMore:
            case Op::Unsharp:
            case Op::HighPass: {
                bool detail = describe(n.op).group == Group::Detail;
                auto radius = distance(n.op == Op::SoftBlur                                                 ? 2.f
                                       : (n.op == Op::Blur || n.op == Op::Sharpen || n.op == Op::SharpMore) ? 1.f
                                                                                                            : p[0]);
                if (radius == 0)
                    break;
                const bool gaussian = n.op == Op::Gaussian || n.op == Op::HighPass || n.op == Op::Unsharp;
                // Resolve short Gaussian kernels directly. The integer
                // coefficients keep the CPU and sampled GPU pass in sync.
                if (gaussian && radius <= 6.f) {
                    const int extent = std::clamp(int(std::round(radius * 1.4f)), 1, 9);
                    for (auto k : {PassKind::BlurX, PassKind::BlurY}) {
                        auto& s = emit(k);
                        s.p[0] = float(extent);
                        int total = 0;
                        for (int i = 0; i <= extent; ++i) {
                            auto coefficient = std::lround(255 * std::exp(-2. * i * i / double(radius * radius)));
                            s.table[i] = Word(coefficient);
                            total += (i ? 2 : 1) * int(coefficient);
                        }
                        s.p[4] = float(total);
                    }
                    if (detail)
                        emit(PassKind::Detail);
                    prepared.steps.back().opacity = n.opacity;
                    break;
                }
                // For wide Gaussian kernels, use three moving windows
                // whose total variance matches the requested radius.
                auto passes = gaussian ? std::clamp(int(std::ceil(radius)), 1, 3) : 1;
                float boxRadius = gaussian ? (.5f * std::sqrt(1 + 3 * radius * radius / passes) - .5f) : radius;
                for (int j = 0; j < passes; ++j) {
                    auto r = std::clamp(int(std::floor(boxRadius + (.5f + j) / passes)), 1, 1024);
                    emit(PassKind::BlurX).p[0] = float(r);
                    emit(PassKind::BlurY).p[0] = float(r);
                }
                if (detail) {
                    auto& v = emit(PassKind::Detail);
                    v.p[1] = n.op == Op::Sharpen ? 85 : n.op == Op::SharpMore ? 175 : p[1];
                }
                prepared.steps.back().opacity = n.opacity;
                break;
            }
            case Op::Watercolor: {
                // A parabolic alpha erosion is exactly separable. Its bias
                // grows with squared distance and controls the inner rim.
                const auto radius = std::clamp(int(std::round(distance(p[0]))), 1, 128);
                for (auto kind : {PassKind::MinimumX, PassKind::MinimumY}) {
                    auto& step = emit(kind);
                    step.p[0] = float(radius);
                    for (int k = 1; k <= radius; ++k)
                        step.table[k] = Word(std::lround(2.55 * p[3] * k * k / (radius * radius)));
                }
                prepared.steps.back().opacity = n.opacity;
                break;
            }
            case Op::Dust:
            case Op::LineWidth: {
                if (!p[0])
                    break;
                bool maximum = n.op == Op::Dust ? !p[2] : p[0] < 0;
                auto radius = std::clamp(std::round(distance(std::abs(p[0]))), 1.f, 128.f);
                emit(maximum ? PassKind::MaximumX : PassKind::MinimumX).p[0] = radius;
                emit(maximum ? PassKind::MaximumY : PassKind::MinimumY).p[0] = radius;
                prepared.steps.back().opacity = n.opacity;
                break;
            }
            default: {
                auto& v = emit(PassKind::Pixel);
                v.opacity = n.opacity;
                switch (n.op) {
                case Op::Tone:
                    v.p[5] = float(std::clamp(grid.dpi * grid.scale / p[0], .125, 65536.));
                    break;
                case Op::Border:
                case Op::Extract:
                    v.p[0] = std::clamp(distance(p[0]), .25f, 64.f);
                    break;
                case Op::Match: {
                    if (stats && stats->count)
                        for (int c = 0; c < 3; ++c)
                            v.p[c] = float(p[c] - double(stats->sum[c]) / stats->count * (p[3] / 100.));
                    break;
                }
                case Op::Mosaic:
                case Op::Crystal:
                case Op::Perlin:
                    v.p[0] = std::max(1.f, std::round(distance(p[0])));
                    break;
                case Op::Lens:
                case Op::Motion:
                case Op::Aberration:
                    v.p[0] = distance(p[0]);
                    break;
                case Op::Ripple:
                case Op::Wave:
                    v.p[0] = float(p[0] * grid.scale);
                    v.p[1] = std::max(1.f, distance(p[1]));
                    break;
                default:
                    break;
                }
                auto direction = [&](float angle) {
                    auto a = angle * std::numbers::pi_v<float> / 180;
                    v.p[6] = std::cos(a);
                    v.p[7] = std::sin(a);
                };
                if (n.op == Op::Motion || n.op == Op::Spin || n.op == Op::Radial)
                    v.p[5] = p[3];
                if (n.op == Op::Motion || n.op == Op::Aberration)
                    direction(p[1]);
                if (n.op == Op::Emboss)
                    direction(p[0]);
                if (n.op == Op::Tone)
                    direction(p[2]);
                if (n.op == Op::Wave)
                    direction(p[3]);
                break;
            }
            }
        }
        prepared.outputs.push_back(last);
    }
    return prepared;
}
}  // namespace retas::fx
