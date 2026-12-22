#include "preview_image.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace retas::studio::media {
namespace {
using namespace spiderui;
struct Region {
    unsigned x, y, w, h;
};
Region painted(const Image& image) {
    const auto w = image.width, h = image.height;
    const auto* rgba = image.rgba.data();
    // An opaque scan often has no alpha channel. Only treat its margin as
    // paper when all four corners agree. Transparent art may contain white ink.
    const auto paper = [&](const std::uint8_t* p) { return p[3] == 255 && std::equal(p, p + 3, rgba); };
    const bool solid = paper(rgba) && paper(rgba + 4 * (w - 1)) && paper(rgba + 4 * std::size_t(w) * (h - 1)) &&
                       paper(rgba + image.rgba.size() - 4);
    unsigned x0 = w, y0 = h, x1 = 0, y1 = 0;
    for (unsigned y = 0; y < h; ++y) {
        auto p = rgba + 4 * std::size_t(y) * w;
        for (unsigned x = 0; x < w; ++x, p += 4) {
            if (!p[3] || (solid && paper(p)))
                continue;
            x0 = std::min(x0, x);
            y0 = std::min(y0, y);
            x1 = std::max(x1, x + 1);
            y1 = std::max(y1, y + 1);
        }
    }
    if (!x1)
        return {0, 0, w, h};
    unsigned pad = std::max(1u, std::max(x1 - x0, y1 - y0) / 16);
    x0 -= std::min(pad, x0);
    y0 -= std::min(pad, y0);
    return {x0, y0, std::min(w, x1 + pad) - x0, std::min(h, y1 + pad) - y0};
}
using ColorSum = std::array<int, 4>;
void blur_pass(const Image& src, Image& dst, unsigned radius, bool vertical) {
    const int length = vertical ? src.height : src.width, lines = vertical ? src.width : src.height;
    const int stride = vertical ? 4 * src.width : 4, step = vertical ? 4 : 4 * src.width;
    const auto r = int(radius), kernel = 2 * r + 1;
    for (int line = 0; line < lines; ++line) {
        ColorSum sum{};
        const auto* first = src.rgba.data() + line * step;
        auto* target = dst.rgba.data() + line * step;
        auto add = [&](int x, int sign) {
            const auto* p = first + std::clamp(x, 0, length - 1) * stride;
            const int a = p[3] * sign;
            for (unsigned k = 0; k < 3; ++k)
                sum[k] += a * p[k];
            sum[3] += a;
        };
        for (int i = -r; i <= r; ++i)
            add(i, 1);
        for (int i = 0; i < length; ++i) {
            auto* p = target + i * stride;
            for (unsigned k = 0; k < 3; ++k)
                p[k] = sum[3] ? (sum[k] + sum[3] / 2) / sum[3] : 0;
            p[3] = (sum[3] + kernel / 2) / kernel;
            add(i - r, -1);
            add(i + r + 1, 1);
        }
    }
}
}  // namespace
spiderui::Picture fit_image(const Picture& src, unsigned edge, bool content) {
    if (!src || !src->width || !src->height || !edge || src->rgba.size() != std::uint64_t(src->width) * src->height * 4)
        throw std::invalid_argument("reference.unsupported");
    const auto r = content ? painted(*src) : Region{0, 0, src->width, src->height};
    const auto extent = std::max(r.w, r.h);
    edge = std::min(edge, extent);
    if (edge == extent && r.w == src->width && r.h == src->height)
        return src;
    const auto width = std::max(1u, unsigned(std::uint64_t(r.w) * edge / extent));
    const auto height = std::max(1u, unsigned(std::uint64_t(r.h) * edge / extent));
    auto out = std::make_shared<Image>(width, height);
    out->color_space = src->color_space;
    using U = std::uint64_t;
    const U weight = U(r.w) * r.h;
    for (U y = 0; y < height; ++y) {
        const U top = y * r.h, bottom = top + r.h;
        for (U x = 0; x < width; ++x) {
            const U left = x * r.w, right = left + r.w;
            U alpha = 0, sums[3]{};
            for (U j = top / height; j * height < bottom; ++j) {
                const auto gy = std::min(bottom, (j + 1) * height) - std::max(top, j * height);
                auto row = src->rgba.data() + 4 * ((r.y + j) * src->width + r.x);
                for (U i = left / width; i * width < right; ++i) {
                    const auto gx = std::min(right, (i + 1) * width) - std::max(left, i * width);
                    const auto* p = row + 4 * i;
                    const auto a = p[3] * gx * gy;
                    alpha += a;
                    for (int k = 0; k < 3; ++k)
                        sums[k] += a * p[k];
                }
            }
            auto* dest = out->rgba.data() + 4 * (y * width + x);
            for (int k = 0; k < 3; ++k)
                dest[k] = alpha ? (sums[k] + alpha / 2) / alpha : 0;
            dest[3] = (alpha + weight / 2) / weight;
        }
    }
    return out;
}
spiderui::Picture blur_image(const Picture& src, unsigned amount) {
    if (!src || !amount)
        return src;
    auto small = fit_image(src, 1536);
    auto a = std::make_shared<Image>(small->width, small->height);
    auto b = std::make_shared<Image>(small->width, small->height);
    b->color_space = src->color_space;
    auto radius =
        std::max(1u, unsigned(std::lround(std::min(100u, amount) * std::max(small->width, small->height) / 3000.)));
    for (int i = 0; i < 3; ++i) {
        blur_pass(i ? *b : *small, *a, radius, false);
        blur_pass(*a, *b, radius, true);
    }
    return b;
}
}  // namespace retas::studio::media
