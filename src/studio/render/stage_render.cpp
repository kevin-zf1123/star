#include "stage_window.hpp"
#include "../../canvas/process.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <future>
#include <stdexcept>
#include <thread>

namespace retas::studio {
namespace {
PreviewPixel cubic(const PreviewPixel* src, int width, int height, int x0, int y0, float x, float y,
                   const canvas::CubicWeights& kernel, float opacity) {
    // PreviewPixel stores coverage against white. Interpolating the deficit
    // avoids black fringes at transparent borders and over cut-out strokes.
    x -= .5f;
    y -= .5f;
    if (x <= x0 - 2.f || y <= y0 - 2.f || x >= x0 + width + 1.f || y >= y0 + height + 1.f)
        return {};
    auto left = int(std::floor(x)), top = int(std::floor(y));
    const auto& u = kernel[unsigned((x - left) * canvas::cubic_phases + .5f)];
    const auto& v = kernel[unsigned((y - top) * canvas::cubic_phases + .5f)];
    left -= x0;
    top -= y0;
    std::array<float, 4> result{};
    for (int j = 0; j < 4; ++j) {
        auto ty = top + j - 1;
        if (ty < 0 || ty >= height || !v[j])
            continue;
        auto row = src + std::size_t(ty) * width;
        std::array<float, 4> line{};
        for (int i = 0; i < 4; ++i) {
            auto tx = left + i - 1;
            if (tx < 0 || tx >= width)
                continue;
            auto s = row[tx];
            if (!s.a)
                continue;
            line[0] += (255 - s.r) * u[i];
            line[1] += (255 - s.g) * u[i];
            line[2] += (255 - s.b) * u[i];
            line[3] += s.a * u[i];
        }
        for (unsigned c = 0; c < 4; ++c)
            result[c] += line[c] * v[j];
    }
    const auto a = std::clamp(int(result[3] * opacity + .5f), 0, 255);
    auto color = [&](int c) { return std::uint8_t(255 - std::clamp(int(result[c] * opacity + .5f), 0, a)); };
    return {color(0), color(1), color(2), std::uint8_t(a)};
}
}  // namespace
void resample_exposure(std::span<const PreviewPixel> source, int sw, int sh, std::span<PreviewPixel> target, int width,
                       int height, const StageSample& transform, std::stop_token stop) {
    resample_exposure_window(source, sw, sh, 0, 0, target, width, height, transform, stop);
}
void resample_exposure_window(std::span<const PreviewPixel> source, int sw, int sh, int x0, int y0,
                              std::span<PreviewPixel> target, int width, int height, const StageSample& transform,
                              std::stop_token stop) {
    if (sw <= 0 || sh <= 0 || width <= 0 || height <= 0 || x0 < 0 || y0 < 0 || x0 > INT_MAX / 2 - sw ||
        y0 > INT_MAX / 2 - sh || std::uint64_t(sw) * sh != source.size() ||
        std::uint64_t(width) * height != target.size() || !(transform.opacity >= 0 && transform.opacity <= 1) ||
        !std::ranges::all_of(transform.inverse, [](double x) { return std::isfinite(x) && std::abs(x) <= 1e16; }))
        throw std::invalid_argument("stage.invalid");
    const auto& m = transform.inverse;
    auto [ix, iy] = transform.inset;
    if (ix < 0 || iy < 0 || ix > width / 2 + 1 || iy > height / 2 + 1)
        throw std::invalid_argument("stage.invalid");
    auto crop = [&] {
        if (!ix && !iy)
            return;
        auto [left, top, w, h] = transform.gate;
        if (!w && !h) {
            w = width;
            h = height;
        }
        if (left < 0 || top < 0 || w <= 0 || h <= 0 || left > width - w || top > height - h || ix > w || iy > h)
            throw std::invalid_argument("stage.invalid");
        for (int y = 0; y < h; ++y) {
            auto row = target.subspan(std::size_t(top + y) * width + left, w);
            if (y < iy || y >= h - iy)
                std::ranges::fill(row, PreviewPixel{});
            else {
                std::fill_n(row.begin(), ix, PreviewPixel{});
                std::fill(row.end() - ix, row.end(), PreviewPixel{});
            }
        }
    };
    if (m[0] == 1 && m[1] == 0 && m[3] == 0 && m[4] == 1 && m[2] == std::trunc(m[2]) && m[5] == std::trunc(m[5]) &&
        std::abs(m[2]) <= INT_MAX / 2 && std::abs(m[5]) <= INT_MAX / 2 && transform.opacity == 1) {
        auto x = int(m[2]) - x0, y = int(m[5]) - y0;
        int begin = std::max(0, -x), end = std::min(width, sw - x);
        for (int j = 0; j < height; ++j) {
            if (stop.stop_requested())
                throw std::runtime_error("Playback canceled");
            auto row = target.subspan(std::size_t(j) * width, width);
            if (begin >= end || j + y < 0 || j + y >= sh) {
                std::ranges::fill(row, PreviewPixel{});
                continue;
            }
            std::fill_n(row.data(), begin, PreviewPixel{});
            std::copy_n(source.data() + std::size_t(j + y) * sw + (begin + x), end - begin, row.data() + begin);
            std::fill(row.begin() + end, row.end(), PreviewPixel{});
        }
        crop();
        return;
    }
    const auto& weights = canvas::cubic_weights();
    std::atomic_int top{0};
    auto run = [&] {
        constexpr int rows = 16;
        const int step = std::clamp(65536 / width, 1, rows);
        std::vector<float> xy(std::size_t(width) * step * 2);
        for (int y = top.fetch_add(step); y < height; y = top.fetch_add(step)) {
            if (stop.stop_requested())
                throw std::runtime_error("Playback canceled");
            int h = std::min(step, height - y);
            const auto count = std::size_t(width) * h;
            canvas::affine_map(m, 0, y, width, h, std::span(xy).first(2 * count), stop);
            auto* out = target.data() + std::size_t(y) * width;
            for (std::size_t i = 0; i < count; ++i)
                out[i] = cubic(source.data(), sw, sh, x0, y0, xy[i], xy[i + count], weights, float(transform.opacity));
        }
    };
    auto parallel = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 4u);
    if (target.size() < 196608)
        parallel = 1;
    std::vector<std::future<void>> tasks;
    for (unsigned i = 1; i < parallel; ++i)
        tasks.push_back(std::async(std::launch::async, run));
    run();
    for (auto& task : tasks)
        task.get();
    crop();
}
}  // namespace retas::studio
