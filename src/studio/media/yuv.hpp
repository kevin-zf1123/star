#pragma once
#include "isom.hpp"
#include <spiderui/ui.hpp>
#include <cmath>
namespace retas::studio::media::iso {
inline spiderui::Picture
yuv420(const Track& track, const std::uint8_t* const planes[], int y_stride, int uv_stride) {
    const auto rotated = track.rotation == 90 || track.rotation == 270;
    auto out = std::make_shared<spiderui::Image>(rotated ? track.height : track.width,
                                                 rotated ? track.width : track.height);
    out->color_space = 1;
    // nclx/nclc matrix coefficients. Untagged SD is treated as 601,
    // untagged HD as 709. Y and chroma have different studio ranges.
    auto hd = track.matrix == 1 || (!track.matrix && track.height >= 720);
    const bool rec2020 = track.matrix == 9;
    const double kr = rec2020 ? .2627
                      : hd    ? .2126
                              : .299,
                 kb = rec2020 ? .0593
                      : hd    ? .0722
                              : .114,
                 kg = 1 - kr - kb;
    const double chroma = track.full_range ? 1. : 255. / 224;
    auto scale = [](double k) { return int(std::lround(k * 16384)); };
    const int cy = scale(track.full_range ? 1. : 255. / 219);
    const int rv = scale(2 * (1 - kr) * chroma), bu = scale(2 * (1 - kb) * chroma),
              gu = scale(-2 * kb * (1 - kb) / kg * chroma), gv = scale(-2 * kr * (1 - kr) / kg * chroma);
    auto channel = [](int v) { return std::uint8_t(std::clamp((v + 8192) >> 14, 0, 255)); };
    for (unsigned y = 0; y < track.height; ++y) {
        auto* luma = planes[0] + std::size_t(y) * y_stride;
        auto* u = planes[1] + std::size_t(y / 2) * uv_stride;
        auto* v = planes[2] + std::size_t(y / 2) * uv_stride;
        for (unsigned x = 0; x < track.width; ++x) {
            const int Y = cy * (int(luma[x]) - (track.full_range ? 0 : 16));
            const int U = int(u[x / 2]) - 128, V = int(v[x / 2]) - 128;
            unsigned dx = x, dy = y;
            if (track.rotation == 90) {
                dx = track.height - y - 1;
                dy = x;
            } else if (track.rotation == 180) {
                dx = track.width - 1 - x;
                dy = track.height - 1 - y;
            } else if (track.rotation == 270) {
                dx = y;
                dy = track.width - 1 - x;
            }
            auto* dst = out->rgba.data() + (std::size_t(dy) * out->width + dx) * 4;
            dst[0] = channel(Y + rv * V);
            dst[1] = channel(Y + gu * U + gv * V);
            dst[2] = channel(Y + bu * U);
            dst[3] = 255;
        }
    }
    return out;
}
} // namespace retas::studio::media::iso
