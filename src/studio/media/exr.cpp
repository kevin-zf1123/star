#include "image.hpp"
#include <OpenEXR/ImfRgbaFile.h>
#include <OpenEXR/ImfStandardAttributes.h>
#include <OpenEXR/ImfIO.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <stdexcept>

namespace retas::studio::media {
namespace {
namespace exr = OPENEXR_IMF_NAMESPACE;
void check(bool value) {
    if (!value)
        throw std::runtime_error("reference.invalid");
}
// Keep the original native path, including UTF-16 filenames on Windows.
class Stream final : public exr::IStream {
    std::ifstream input;
    std::uint64_t length;

public:
    explicit Stream(const fs::path& path)
        : exr::IStream("reference.exr"), input(path, std::ios::binary), length(fs::file_size(path)) {
        check(input.good() && length <= std::numeric_limits<std::streamoff>::max());
    }
    bool read(char* bytes, int count) override {
        check(count >= 0 && bool(input.read(bytes, count)));
        return tellg() < length;
    }
    std::uint64_t tellg() override {
        auto at = input.tellg();
        check(at >= 0);
        return std::uint64_t(at);
    }
    void seekg(std::uint64_t pos) override { check(pos <= length && bool(input.seekg(std::streamoff(pos)))); }
    void clear() override { input.clear(); }
};
float unit(float v) {
    return std::isnan(v) ? 0.f : std::clamp(v, 0.f, 1.f);
}
std::uint8_t encode(float value) {
    const float v = unit(value);
    const float srgb = v <= .0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.f / 2.4f) - .055f;
    return std::uint8_t(std::lround(srgb * 255));
}
} // namespace
spiderui::Picture exr_image(const fs::path& path) {
    try {
        Stream input(path);
        exr::RgbaInputFile source(input);
        const auto window = source.dataWindow();
        const auto w = std::int64_t(window.max.x) - window.min.x + 1,
                   h = std::int64_t(window.max.y) - window.min.y + 1;
        std::vector<exr::Rgba> raster;
        check(w > 0 && h > 0 && w <= INT_MAX && h <= INT_MAX && std::uint64_t(w) * h <= raster.max_size());
        raster.resize(std::size_t(w) * h);
        source.setFrameBuffer(exr::ComputeBasePointer(raster.data(), window), 1, w);
        source.readPixels(window.min.y, window.max.y);
        auto view = std::make_shared<spiderui::Image>(unsigned(w), unsigned(h));
        view->color_space = 1;
        const auto& header = source.header();
        const auto to_rgb = exr::hasChromaticities(header) ? exr::RGBtoXYZ(exr::chromaticities(header), 1.f) *
                                                                 exr::XYZtoRGB(exr::Chromaticities{}, 1.f)
                                                           : IMATH_NAMESPACE::M44f{};
        auto* p = view->rgba.data();
        for (auto pixel : raster) {
            const float a = unit(pixel.a);
            IMATH_NAMESPACE::V3f c(float(pixel.r), float(pixel.g), float(pixel.b));
            if (a > 0)
                c /= a;
            c = c * to_rgb;
            *p++ = encode(c.x);
            *p++ = encode(c.y);
            *p++ = encode(c.z);
            *p++ = std::uint8_t(std::lround(a * 255.f));
        }
        return view;
    } catch (const std::exception&) {
        throw std::runtime_error("reference.invalid");
    }
}
} // namespace retas::studio::media
