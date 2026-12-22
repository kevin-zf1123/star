#pragma once
#include <cstdint>
#include <array>
#include <future>
#include <memory>
#include <span>
#include <string>

namespace retas::studio {
struct SamplePoint {
    std::int32_t x{}, y{};  // Q8 pixel indices. Zero is the first pixel centre.
};
// Packed 0xAABBGGRR pixels. Interpolate associated RGB then unassociate once.
// The input contains a cropped immutable source, independent of output order.
class WarpSampler {
    struct Gpu;
    struct Timings {
        std::array<double, 3> cost[2]{};
        std::uint64_t count[2]{};
    };
    std::array<Timings, 32> timings_{};
    std::future<std::unique_ptr<Gpu>> starting_;
    unsigned gpu_batches_{}, cpu_batches_{};
    std::unique_ptr<Gpu> gpu_;
    bool enabled_{}, accelerated_{};
    std::string failure_, device_;

public:
    explicit WarpSampler(bool enable);
    ~WarpSampler();
    // Called only by the stroke worker. A not-yet-ready accelerator leaves
    // this batch on the CPU, including when the user presses during warmup.
    void warm();
    bool prefer_device(std::size_t pixels, bool automatic);
    void measured(std::size_t pixels, bool gpu, double nanoseconds);
    unsigned on_device() const { return gpu_batches_; }
    unsigned on_cpu() const { return cpu_batches_; }
    static bool available();
    bool accelerated() const { return accelerated_; }
    const std::string& device() const { return device_; }
    const std::string& fallback() const { return failure_; }
    void sample(std::span<const std::uint32_t> source, int width, int height, std::span<const SamplePoint>,
                std::span<std::uint32_t>);
};
}  // namespace retas::studio
