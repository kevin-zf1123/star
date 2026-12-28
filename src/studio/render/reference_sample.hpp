#pragma once
#include "retas/studio/render.hpp"
#include <cmath>

namespace retas::studio {
// Reference texels carry coverage against white. Keep it through interpolation
// so the picker can recover the original ink before applying any display tint.
inline PreviewPixel reference_texel(const ReferenceView& ref, int x, int y) {
    if (ref.flip_x)
        x = ref.width - 1 - x;
    if (ref.flip_y)
        y = ref.height - 1 - y;
    return ref.pixels[std::size_t(y) * ref.width + x];
}

// Evaluate absolute destination pixel centers for a full frame, a pen patch
// or a single probe. The span belongs to the drawing's current preview.
class ReferenceSampler {
    ReferenceView ref;
    ReferencePose inverse;
    bool warped, reduce;
    Homography projection;

    PreviewPixel sample(int x, int y) const {
        if (x < 0 || x >= ref.width || y < 0 || y >= ref.height)
            return {};
        return reference_texel(ref, x, y);
    }
    PreviewPixel bilinear(double x, double y) const {
        const ContinuousViewPoint p{x - ref.offset_x, y - ref.offset_y};
        const auto point = warped ? projection.project(p) : std::optional{inverse.map(p)};
        if (!point)
            return {};
        const double u = point->x - .5, v = point->y - .5;
        if (!(u > -1 && v > -1 && u < ref.width && v < ref.height))
            return {};
        const int x0 = int(std::floor(u)), y0 = int(std::floor(v));
        const auto tl = sample(x0, y0);
        if (u == x0 && v == y0)
            return tl;
        const auto tr = sample(x0 + 1, y0), bl = sample(x0, y0 + 1), br = sample(x0 + 1, y0 + 1);
        if (!(tl.a | tr.a | bl.a | br.a))
            return {};
        auto channel = [&](auto member) {
            const auto a = std::lerp(double(tl.*member), double(tr.*member), u - x0);
            const auto b = std::lerp(double(bl.*member), double(br.*member), u - x0);
            return std::uint8_t(std::lround(std::lerp(a, b, v - y0)));
        };
        return {channel(&PreviewPixel::r), channel(&PreviewPixel::g), channel(&PreviewPixel::b),
                channel(&PreviewPixel::a)};
    }

public:
    explicit ReferenceSampler(const ReferenceView& view)
        : ref(view), inverse(ref.pose.inverse()), warped(ref.warp != Homography{}),
          reduce(ref.high_quality && std::hypot(inverse.a, inverse.b) > 1.01),
          projection(warped ? (ref.pose.matrix() * ref.warp).inverse() : Homography{}) {}

    PreviewPixel at(double x, double y) const {
        if (!reduce)
            return bilinear(x, y);
        const auto a = bilinear(x - .25, y - .25), b = bilinear(x + .25, y - .25);
        const auto c = bilinear(x - .25, y + .25), d = bilinear(x + .25, y + .25);
        auto mean = [&](auto channel) {
            return std::uint8_t((a.*channel + b.*channel + c.*channel + d.*channel + 2) / 4);
        };
        return {mean(&PreviewPixel::r), mean(&PreviewPixel::g), mean(&PreviewPixel::b), mean(&PreviewPixel::a)};
    }
};
}  // namespace retas::studio
