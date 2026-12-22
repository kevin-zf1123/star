#include "warp_gpu.hpp"
#ifdef STAR_GPU_WARP
#include "compute_buffers.hpp"
#include "star_warp.hpp"
#endif
#include <chrono>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace retas::studio {
namespace {
using U = std::uint32_t;
U interpolate(std::span<const U> pixels, U w, U h, SamplePoint pos) {
    const auto x = std::clamp(pos.x, 0, int((w - 1) * 256)), y = std::clamp(pos.y, 0, int((h - 1) * 256));
    const U i = U(x) >> 8, j = U(y) >> 8, u = U(x) & 255, v = U(y) & 255;
    const U k = std::min(w - 1, i + 1), l = std::min(h - 1, j + 1);
    const U a = pixels[j * w + i];
    if (!(u | v))
        return a;
    const U b = pixels[j * w + k], c = pixels[l * w + i], d = pixels[l * w + k];
    const U wa = (a >> 24) * (256 - u) * (256 - v), wb = (b >> 24) * u * (256 - v), wc = (c >> 24) * (256 - u) * v,
            wd = (d >> 24) * u * v;
    const U sum = wa + wb + wc + wd, alpha = (sum + 32768) >> 16;
    if (!alpha)
        return 0x00ffffff;
    auto component = [&](unsigned shift) {
        auto q = [&](U p) { return (p >> shift) & 255u; };
        return ((q(a) * wa + q(b) * wb + q(c) * wc + q(d) * wd + sum / 2) / sum) << shift;
    };
    return component(0) | component(8) | component(16) | (alpha << 24);
}
}  // namespace
#ifdef STAR_GPU_WARP
struct WarpSampler::Gpu {
    compute::Device owner = compute::create_device();
    SDL_GPUDevice* device = owner.get();
    compute::Pipeline pipeline = compute::kernel(device, shader_code, sizeof(shader_code), 2);
    compute::Pair source, coords, dest;
    void run(std::span<const U> pixels, int w, int h, std::span<const SamplePoint> xy, std::span<U> out) {
        static_assert(sizeof(SamplePoint) == 8);
        using namespace compute;
        auto load = [&](Pair& pair, auto data) {
            pair.reserve(device, data.size_bytes(), true);
            Mapped target(device, pair);
            std::memcpy(target.data, data.data(), data.size_bytes());
        };
        load(source, pixels);
        load(coords, xy);
        dest.reserve(device, out.size_bytes(), false);
        Command cmd(device);
        source.copy(cmd, U(pixels.size_bytes()), true);
        coords.copy(cmd, U(xy.size_bytes()), true);
        auto side = (U(std::ceil(std::sqrt(double(xy.size())))) + 7u) & ~7u;
        const std::array<U, 4> grid{U(w), U(h), side, U(out.size())};
        SDL_PushGPUComputeUniformData(cmd.cmd, 0, grid.data(), sizeof(grid));
        SDL_GPUStorageBufferReadWriteBinding dst{};
        dst.buffer = dest.buffer.get();
        auto* pass = check(SDL_BeginGPUComputePass(cmd.cmd, nullptr, 0, &dst, 1));
        SDL_BindGPUComputePipeline(pass, pipeline.get());
        SDL_GPUBuffer* read[]{source.buffer.get(), coords.buffer.get()};
        SDL_BindGPUComputeStorageBuffers(pass, 0, read, 2);
        SDL_DispatchGPUCompute(pass, side / 8, side / 8, 1);
        SDL_EndGPUComputePass(pass);
        dest.copy(cmd, U(out.size_bytes()), false);
        cmd.submit();
        Mapped result(device, dest);
        std::memcpy(out.data(), result.data, out.size_bytes());
    }
};
bool WarpSampler::available() {
    return true;
}
#else
struct WarpSampler::Gpu {};
bool WarpSampler::available() {
    return false;
}
#endif
WarpSampler::WarpSampler(bool enable) : enabled_(enable) {
}
WarpSampler::~WarpSampler() = default;
void WarpSampler::warm() {
#ifdef STAR_GPU_WARP
    if (!enabled_ || starting_.valid() || gpu_ || !SDL_WasInit(SDL_INIT_VIDEO) ||
        std::endian::native != std::endian::little)
        return;
    try {
        starting_ = std::async(std::launch::async, [] {
            auto gpu = std::make_unique<Gpu>();
            const std::array<U, 1> source{0xff7f2090};
            std::array<U, 1> result{};
            const std::array<SamplePoint, 1> pixel{};
            gpu->run(source, 1, 1, pixel, result);
            if (result != source)
                throw std::runtime_error("Invalid warp device sample");
            return gpu;
        });
    } catch (const std::exception& e) {
        failure_ = e.what();
        enabled_ = false;
    }
#endif
}
bool WarpSampler::prefer_device(std::size_t pixels, bool automatic) {
    if (!enabled_ || !pixels)
        return false;
    if (starting_.valid()) {
        if (starting_.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
            return false;
        try {
            gpu_ = starting_.get();
        } catch (const std::exception& e) {
            failure_ = e.what();
            enabled_ = false;
            return false;
        }
    }
    if (!automatic)
        return true;
    auto& t = timings_[std::min<unsigned>(31, std::bit_width(pixels) - 1)];
    if (t.count[0] < 3 || t.count[1] < 3)
        return t.count[1] <= t.count[0];
    auto median = [](auto a) {
        std::sort(a.begin(), a.end());
        return a[1];
    };
    auto best = median(t.cost[1]) < median(t.cost[0]);
    // Occasionally remeasure the other route under the current system load.
    return ((t.count[0] + t.count[1]) % 64) == 0 ? !best : best;
}
void WarpSampler::measured(std::size_t pixels, bool gpu, double nanoseconds) {
    if (!pixels || !(nanoseconds > 0))
        return;
    if (gpu)
        ++gpu_batches_;
    else
        ++cpu_batches_;
    auto& t = timings_[std::min<unsigned>(31, std::bit_width(pixels) - 1)];
    t.cost[gpu][t.count[gpu]++ % 3] = nanoseconds / double(pixels);
}
void WarpSampler::sample(std::span<const U> src, int w, int h, std::span<const SamplePoint> xy, std::span<U> out) {
    accelerated_ = false;
    if (w <= 0 || h <= 0 || w - 1 > INT32_MAX / 256 || h - 1 > INT32_MAX / 256 || std::size_t(w) * h != src.size() ||
        src.size() > UINT32_MAX || xy.size() != out.size())
        throw std::invalid_argument("Invalid warp area");
    if (out.empty())
        return;
#ifdef STAR_GPU_WARP
    if (enabled_ && src.size_bytes() <= UINT32_MAX && xy.size_bytes() <= UINT32_MAX && SDL_WasInit(SDL_INIT_VIDEO) &&
        std::endian::native == std::endian::little) {
        try {
            if (!gpu_) {
                if (starting_.valid())
                    gpu_ = starting_.get();
                else
                    gpu_ = std::make_unique<Gpu>();
            }
            if (device_.empty()) {
#if defined(SDL_PROP_GPU_DEVICE_NAME_STRING) && !defined(_WIN32)
                auto properties = SDL_GetGPUDeviceProperties(gpu_->device);
                device_ = SDL_GetStringProperty(properties, SDL_PROP_GPU_DEVICE_NAME_STRING, "");
                device_ += " · ";
#endif
                device_ += SDL_GetGPUDeviceDriver(gpu_->device);
            }
            gpu_->run(src, w, h, xy, out);
            accelerated_ = true;
            return;
        } catch (const std::exception& e) {
            failure_ = e.what();
            enabled_ = false;
            gpu_.reset();
        }
    }
#endif
    std::transform(xy.begin(), xy.end(), out.begin(), [&](auto p) { return interpolate(src, U(w), U(h), p); });
}
}  // namespace retas::studio
