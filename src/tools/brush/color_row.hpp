#pragma once
#include "retas/brush/engine.hpp"
#include <algorithm>
namespace retas::brush::plot {
// Brush coverage and opacity are Q15. The normal case uses the same two
// independent rounding steps as composite(), including barely visible ink.
inline Pixel normal_color(Pixel base, Pixel ink, unsigned coverage, unsigned opacity) {
    auto source = (opacity * (unsigned(ink.a) + 1) + 32768u) >> 16;
    auto k = (coverage * source + 16384u) >> 15;
    if (!k)
        return base;
    auto a = base.a / 257u;
    if (!a)
        return Pixel::rgba8(ink.r / 257, ink.g / 257, ink.b / 257, (k - 1) >> 7);
    auto out = a + (((255 - a) * k + 16384u) >> 15);
    auto t = a == 255 ? k : std::min(32768u, 255u * k / out);
    auto component = [t](unsigned dst, unsigned src) {
        return ((32768u - t) * (dst / 257u) + t * (src / 257u) + 16384u) >> 15;
    };
    return Pixel::rgba8(component(base.r, ink.r), component(base.g, ink.g), component(base.b, ink.b), out);
}
class ColorWriter {
    const Raster& base_;
    Raster& output_;
    int y_;
    int begin_{}, end_{};
    ColorRead8 src_;
    ColorRow8 dst_;

public:
    ColorWriter(const Raster& original, Raster& out, int y) : base_(original), output_(out), y_(y) {}
    void store(int x, Pixel pigment, Composite mode, unsigned coverage, unsigned opacity, bool refresh) {
        if (base_.depth != 32) {
            auto dst = base_.pixel(x, y_);
            auto value = composite(dst, pigment, mode, coverage, opacity);
            if (value != dst || refresh)
                output_.set_pixel(x, y_, value);
            return;
        }
        if (x >= end_ || x < begin_) {
            src_ = base_.read_row8(x, y_);
            dst_ = {};
            begin_ = x;
            end_ = x + src_.count;
        }
        const auto index = x - begin_;
        const auto dst = src_.at(index);
        const auto value = mode == Composite::Normal ? normal_color(dst, pigment, coverage, opacity)
                                                     : composite(dst, pigment, mode, coverage, opacity);
        if (value == dst && !refresh)
            return;
        if (!dst_.r)
            dst_ = output_.writable_row8(begin_, y_);
        dst_.r[index] = std::uint8_t(value.r / 257);
        dst_.g[index] = std::uint8_t(value.g / 257);
        dst_.b[index] = std::uint8_t(value.b / 257);
        dst_.a[index] = std::uint8_t(value.a / 257);
    }
};
}  // namespace retas::brush::plot
