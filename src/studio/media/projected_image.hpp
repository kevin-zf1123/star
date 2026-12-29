#pragma once
#include "retas/studio/projection.hpp"
#include "retas/document.hpp"
#include "retas/native_preference_host.hpp"
#include <spiderui/ui.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

namespace retas::studio::media {
// Unit-square texture coordinates are shared by CLIP corners, canvas
// previews, the light-table tool, movie export and the raster materializer.
struct ProjectedImage {
    Homography inverse;
    Quadrilateral corners;
    explicit ProjectedImage(const Homography& transform)
        : inverse(transform.inverse()),
          corners{transform.map({0, 0}), transform.map({1, 0}), transform.map({1, 1}), transform.map({0, 1})} {}
    Rect bounds(Rect region) const {
        const auto [a, b, c, d] = corners;
        auto edge = [](double v, int low, int length) {
            return static_cast<int>(
                std::clamp(std::ceil(v - .5), static_cast<double>(low), static_cast<double>(low) + length));
        };
        const auto [left, right] = std::minmax({a.x, b.x, c.x, d.x});
        const auto [top, bottom] = std::minmax({a.y, b.y, c.y, d.y});
        const auto x = edge(left, region.x, region.width), y = edge(top, region.y, region.height);
        return {x, y, edge(right, region.x, region.width) - x, edge(bottom, region.y, region.height) - y};
    }
    template <class Row, class Pixel> void visit(Rect region, Row row, Pixel pixel) const {
        const auto b = bounds(region);
        if (!b.width || !b.height)
            return;
        const auto& m = inverse.m;
        for (int y = b.y; y < b.y + b.height; ++y) {
            row(y);
            const auto u = m[1] * (y + .5) + m[2], v = m[4] * (y + .5) + m[5], w = m[7] * (y + .5) + m[8];
            for (int x = b.x; x < b.x + b.width; ++x) {
                const auto s = x + .5, z = w + m[6] * s;
                if (!(z > 0))
                    continue;
                const double tx = (u + m[0] * s) / z, ty = (v + m[3] * s) / z;
                if (tx >= 0 && tx < 1 && ty >= 0 && ty < 1)
                    pixel(x, y, tx, ty);
            }
        }
    }
    template <class Row, class Pixel>
    void sample(const spiderui::Image& image, Rect region, Row row, Pixel pixel) const {
        visit(region, row, [&](int x, int y, double u, double v) {
            const auto sx = std::min(static_cast<unsigned>(u * image.width), image.width - 1);
            const auto sy = std::min(static_cast<unsigned>(v * image.height), image.height - 1);
            pixel(x, y, image.rgba.data() + 4 * (std::size_t(sy) * image.width + sx));
        });
    }
};
std::array<std::uint8_t, 4> bicubic_pixel(const spiderui::Image&, double u, double v);
spiderui::Picture material_texture(const Raster&);
std::shared_ptr<const Raster> material_raster(const spiderui::Image&, double dpi);
void align_film_page(DocumentData&, const BaseInfo&);
DocumentData fit_film(const spiderui::Picture&, const BaseInfo&, const std::string&, NativePreferenceEncoding);
Raster place_material(const spiderui::Image&, const Homography&, const Raster& target);
}  // namespace retas::studio::media
