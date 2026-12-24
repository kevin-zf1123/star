#include "resample.hpp"
#include "../../canvas/parallel.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace retas::studio::media {
namespace {
struct Weight {
    int source;
    float value;
};
struct Row {
    std::size_t begin, end;
};
double kernel(double d, ScaleFilter method) {
    d = std::abs(d);
    if (method == ScaleFilter::Linear)
        return std::max(0., 1 - d);
    if (method == ScaleFilter::Lanczos) {
        if (d == 0)
            return 1;
        if (d >= 3)
            return 0;
        auto a = d * std::numbers::pi;
        return 3 * std::sin(a) * std::sin(a / 3) / (a * a);
    }
    const double b = method == ScaleFilter::Mitchell ? 1. / 3 : 0., c = (1 - b) * .5;
    if (d < 1)
        return ((12 - 9 * b - 6 * c) * d * d * d + (-18 + 12 * b + 6 * c) * d * d + 6 - 2 * b) / 6;
    if (d < 2)
        return ((-b - 6 * c) * d * d * d + (6 * b + 30 * c) * d * d + (-12 * b - 48 * c) * d + 8 * b + 24 * c) / 6;
    return 0;
}
struct Axis {
    std::vector<Weight> taps;
    std::vector<Row> rows;
    Axis(int src, int dst, ScaleFilter method) {
        double scale = double(src) / dst;
        rows.reserve(dst);
        for (int i = 0; i < dst; ++i) {
            auto begin = taps.size();
            const double center = (i + .5) * scale - .5;
            if (src == dst || method == ScaleFilter::Nearest) {
                taps.push_back({std::clamp(int(std::floor(center + .5)), 0, src - 1), 1});
            } else {
                const auto blur = std::max(1., scale);
                const double radius = blur * (method == ScaleFilter::Lanczos  ? 3
                                              : method == ScaleFilter::Linear ? 1
                                              : method == ScaleFilter::Area   ? .5
                                                                              : 2);
                double total = 0;
                for (int k = int(std::floor(center - radius)); k <= int(std::ceil(center + radius)); ++k) {
                    auto value = method == ScaleFilter::Area
                                     ? std::max(0., std::min((i + 1) * scale, k + 1.) - std::max(i * scale, double(k)))
                                     : kernel((k - center) / blur, method);
                    if (value == 0)
                        continue;
                    const int tap = std::clamp(k, 0, src - 1);
                    if (taps.size() > begin && tap == taps.back().source)
                        taps.back().value += float(value);
                    else
                        taps.push_back({tap, float(value)});
                    total += value;
                }
                if (!std::isfinite(total) || std::abs(total) < 1e-12)
                    throw std::invalid_argument("export.dimensions");
                for (auto k = begin; k < taps.size(); ++k)
                    taps[k].value /= float(total);
            }
            rows.push_back({begin, taps.size()});
        }
    }
    auto at(int i) const {
        const auto [a, b] = rows[i];
        return std::span(taps).subspan(a, b - a);
    }
};
std::uint8_t rounded(float a) {
    return std::uint8_t(std::clamp(a + .5f, 0.f, 255.f));
}
}  // namespace
Bytes resize_rgba(std::span<const std::uint8_t> input, int w, int h, int dw, int dh, ScaleFilter method,
                  std::stop_token stop) {
    if (w <= 0 || h <= 0 || dw <= 0 || dh <= 0 || std::max({w, h, dw, dh}) > 131072 ||
        std::size_t(w) * h * 4 != input.size() || std::uint64_t(dw) * dh > 128u * 1024 * 1024 ||
        method > ScaleFilter::Mitchell)
        throw std::invalid_argument("export.dimensions");
    if (w == dw && h == dh)
        return {input.begin(), input.end()};
    Axis x(w, dw, method), y(h, dh, method);
    Bytes output(std::size_t(dw) * dh * 4);
    // Use a row-sized working set and accumulate associated RGB. Transparent
    // padding cannot inject white or black fringes into scaled line art.
    canvas::parallel_tiles(dh, std::uint64_t(dw) * dh >= 32768, stop, [&](std::size_t j) {
        auto* row = output.data() + std::size_t(j) * dw * 4;
        if (method == ScaleFilter::Nearest) {
            auto* src = input.data() + std::size_t(y.at(j).front().source) * w * 4;
            for (int i = 0; i < dw; ++i)
                std::copy_n(src + x.at(i).front().source * 4, 4, row + i * 4);
            return;
        }
        std::vector<std::array<float, 4>> work(dw);
        for (auto [iy, wy] : y.at(j)) {
            if (stop.stop_requested())
                throw std::runtime_error("movie.cancelled");
            const auto* src = input.data() + std::size_t(iy) * w * 4;
            for (int i = 0; i < dw; ++i) {
                float r = 0, g = 0, b = 0, a = 0;
                for (auto [ix, wx] : x.at(i)) {
                    const auto* p = src + ix * 4;
                    const float k = wx * p[3];
                    r += k * p[0];
                    g += k * p[1];
                    b += k * p[2];
                    a += k;
                }
                auto& q = work[i];
                q[0] += r * wy;
                q[1] += g * wy;
                q[2] += b * wy;
                q[3] += a * wy;
            }
        }
        for (auto& v : work) {
            float inv = v[3] > .5f ? 1.f / v[3] : 0.f;
            row[0] = rounded(v[0] * inv);
            row[1] = rounded(v[1] * inv);
            row[2] = rounded(v[2] * inv);
            row[3] = rounded(v[3]);
            row += 4;
        }
    });
    return output;
}
}  // namespace retas::studio::media
