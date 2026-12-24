#pragma once
#include <spiderui/ui.hpp>
#include <algorithm>
#include <cmath>
#include <climits>
#include <numbers>
#include <map>

namespace retas::studio::symbols {
namespace ui = spiderui;
using ui::Point;
struct Ink {
    unsigned side;
    float scale;
    std::shared_ptr<ui::Image> image;
    explicit Ink(unsigned pixels) : side(pixels), scale(pixels / 24.f), image(std::make_shared<ui::Image>(side, side)) {
        // White RGB outside the glyph prevents dark halos under linear sampling.
        for (std::size_t i = 0; i < image->rgba.size(); i += 4)
            image->rgba[i] = image->rgba[i + 1] = image->rgba[i + 2] = 255;
    }
    void edge(Point a, Point b, float width = 1.75f) {
        const auto dx = b.x - a.x, dy = b.y - a.y;
        const float n = dx * dx + dy * dy;
        auto bound = [this](float f) { return std::clamp(int(std::floor(f * scale)), 0, int(side) - 1); };
        const auto l = bound(std::min(a.x, b.x) - width), r = bound(std::max(a.x, b.x) + width);
        const auto t = bound(std::min(a.y, b.y) - width), bottom = bound(std::max(a.y, b.y) + width);
        for (int j = t; j <= bottom; ++j)
            for (int i = l; i <= r; ++i) {
                const float x = (i + .5f) / scale - a.x, y = (j + .5f) / scale - a.y;
                float f = n ? std::clamp((x * dx + y * dy) / n, 0.f, 1.f) : 0;
                const float coverage =
                    std::clamp((width * .5f - std::hypot(x - dx * f, y - dy * f)) * scale + .5f, 0.f, 1.f);
                auto p = image->rgba.data() + (j * side + i) * 4;
                p[0] = p[1] = p[2] = 255;
                p[3] = std::max(p[3], std::uint8_t(std::lround(255 * coverage)));
            }
    }
    void line(std::initializer_list<Point> path, float w = 1.75f) {
        auto p = *path.begin();
        for (auto it = path.begin() + 1; it != path.end(); ++it) {
            edge(p, *it, w);
            p = *it;
        }
    }
    void dot(float x, float y, float size = 3) { edge({x, y}, {x, y}, size); }
    void arc(float x, float y, float radius, float from = 0, float to = 360, float width = 1.75f) {
        auto at = [&](float deg) {
            auto a = deg * std::numbers::pi_v<float> / 180;
            return Point{x + radius * std::cos(a), y + radius * std::sin(a)};
        };
        // Subdivide circular paths in device space rather than retaining a
        // fixed polygon when the user enlarges the orb on a Retina screen.
        const auto arc_length = std::abs(to - from) * std::numbers::pi_v<float> / 180 * radius * scale;
        const int n = std::max(1, int(std::ceil(arc_length)));
        auto p = at(from);
        for (int i = 1; i <= n; ++i) {
            auto q = at(std::lerp(from, to, float(i) / n));
            edge(p, q, width);
            p = q;
        }
    }
    void rect(float x, float y, float w, float h, float r = 1.6f) {
        arc(x + r, y + r, r, 180, 270);
        arc(x + w - r, y + r, r, 270, 360);
        arc(x + w - r, y + h - r, r, 0, 90);
        arc(x + r, y + h - r, r, 90, 180);
        edge({x + r, y}, {x + w - r, y});
        edge({x + w, y + r}, {x + w, y + h - r});
        edge({x + r, y + h}, {x + w - r, y + h});
        edge({x, y + r}, {x, y + h - r});
    }
};
template <class Shape, class K> void symbol_image(ui::Painter& p, ui::Rect b, K g, ui::Color c, float size) {
    const auto s = std::min({b.w, b.h, size});
    const float pixels = std::round(s * p.scale());
    if (!(pixels >= 1 && pixels <= float(INT_MAX) / 2))
        return;
    const auto side = unsigned(pixels);
    struct Images {
        ui::Picture current;
        std::map<unsigned, std::weak_ptr<const ui::Image>> sizes;
    };
    static thread_local std::map<K, Images> icons;
    auto& active = icons[g];
    auto& versions = active.sizes;
    auto img = versions[side].lock();
    if (!img) {
        std::erase_if(versions, [](const auto& entry) { return entry.second.expired(); });
        img = Shape(side).make(g);
        versions[side] = img;
    }
    active.current = img;
    const auto dpi = p.scale();
    const auto x = std::round((b.x + b.w * .5f) * dpi - pixels * .5f) / dpi;
    const auto y = std::round((b.y + b.h * .5f) * dpi - pixels * .5f) / dpi;
    p.transformed_image({x, y, pixels / dpi, pixels / dpi}, img, {}, c);
}

}  // namespace retas::studio::symbols
