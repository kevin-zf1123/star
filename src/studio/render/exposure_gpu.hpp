#pragma once
#include "retas/studio/render.hpp"
#include <stop_token>
namespace retas::studio {
struct ExposureLayer {
    int width{}, height{};
    std::span<const PreviewPixel> pixels;
    std::optional<ExposureStyle> track;
};
// One instance per cache job. It owns its compute queue and releases scratch
// buffers on cancellation or completion, separately from the UI swapchain.
class ExposureMixer {
    struct Gpu;
    std::unique_ptr<Gpu> device_;
    bool enable_{}, last_gpu_{};
    std::string error_;

public:
    explicit ExposureMixer(bool enable);
    ~ExposureMixer();
    Thumbnail mix(std::span<const ExposureLayer>, int width, int height, ThumbnailRequest, std::stop_token);
    bool accelerated() const { return last_gpu_; }
    const std::string& fallback() const { return error_; }
    static bool available();
};
}  // namespace retas::studio
