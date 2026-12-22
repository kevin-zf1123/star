#include "score_page_internal.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/numeric.hpp"
#include <cmath>
#include <bit>
#include <algorithm>
#ifdef RETAS_HAS_PLATFORM_TEXT
#include <spiderui/text.hpp>
#endif

namespace retas::score_page_detail {
int font_height(int points, const ScorePageFont& f) {
    if (points < -4096 || points > 4096 || f.dpi < 1 || f.dpi > 600 || f.screen_dpi < 96 || f.screen_dpi > 600)
        throw std::invalid_argument("Score font environment exceeds bounded profile");
    const auto scaled = legacy_rt_mul_div(points, f.dpi, 72);
    if (!scaled)
        throw std::invalid_argument("Score font height overflow");
    int height = std::bit_cast<std::int16_t>(std::uint16_t(-*scaled));
    if (f.screen_dpi > 96)
        height = (height < 0 ? -1 : 1) * (std::abs(height) * 96 + f.screen_dpi / 2) / f.screen_dpi;
    return std::bit_cast<std::int16_t>(std::uint16_t(height));
}
void validate_font(const ScorePageFont& selected) {
    if (selected.family.empty() || selected.family.size() > 1024 || selected.family.find('\0') != std::string::npos ||
        selected.dpi < 1 || selected.dpi > 600 || selected.screen_dpi < 96 || selected.screen_dpi > 600)
        throw std::invalid_argument("Invalid Score page font environment");
}
#ifdef RETAS_HAS_PLATFORM_TEXT
namespace {
// Page commands use native COLORREF (R in the low byte). Work in that
// representation until the final conversion to the document's BGRA tiles.
struct Painter {
    int width, height;
    const ScorePageFont& font;
    Budget& budget;
    std::vector<std::uint32_t> pixels;
    int left{}, top{}, right{}, bottom{};
    std::uint32_t color{};
    std::vector<double> crossings;

    Painter(int w, int h, const ScorePageFont& f, Budget& b)
        : width(w), height(h), font(f), budget(b), pixels(std::size_t(w) * h, 0xffffff) {}
    void clip(Rect r) {
        left = std::max(0, int(std::round(r.left)));
        top = std::max(0, int(std::round(r.top)));
        right = std::min(width, int(std::round(r.right)));
        bottom = std::min(height, int(std::round(r.bottom)));
    }
    void span(int y, int a, int b) {
        if (y < top || y >= bottom)
            return;
        a = std::max(a, left);
        b = std::min(b, right);
        if (a >= b)
            return;
        auto* row = pixels.data() + std::size_t(y) * width;
        std::fill(row + a, row + b, color);
    }
    void polygon(std::span<const Point> points) {
        if (points.size() < 3)
            return;
        double first = points[0].y, last = first;
        for (auto p : points) {
            first = std::min(p.y, first);
            last = std::max(p.y, last);
        }
        if (points.size() > crossings.capacity()) {
            budget.allocate((points.size() - crossings.capacity()) * sizeof(double));
            crossings.reserve(points.size());
        }
        for (int y = std::max(top, int(std::ceil(first))); y < std::min(bottom, int(std::ceil(last))); ++y) {
            budget.visit(points.size());
            crossings.clear();
            auto a = points.back();
            for (auto b : points) {
                if ((a.y > y) != (b.y > y))
                    crossings.push_back(a.x + (b.x - a.x) * (y - a.y) / (b.y - a.y));
                a = b;
            }
            std::ranges::sort(crossings);
            for (std::size_t i = 1; i < crossings.size(); i += 2)
                span(y, int(std::ceil(crossings[i - 1])), int(std::ceil(crossings[i])));
        }
    }
    void line(Point a, Point b, int pen, bool inclusive) {
        const double dx = b.x - a.x, dy = b.y - a.y;
        if (inclusive) {
            b.x += (dx > 0) - (dx < 0);
            b.y += (dy > 0) - (dy < 0);
        }
        const double length = std::hypot(dx, dy);
        if (length == 0)
            return;
        const double rx = -.5 * pen * dy / length, ry = .5 * pen * dx / length;
        // Integer grid samples include the first endpoint in either direction.
        if (dy < 0) {
            a.y += .5;
            b.y += .5;
        }
        if (dx < 0) {
            a.x += .5;
            b.x += .5;
        }
        polygon(std::array<Point, 4>{
            {{a.x + rx, a.y + ry}, {b.x + rx, b.y + ry}, {b.x - rx, b.y - ry}, {a.x - rx, a.y - ry}}});
    }
    void shape(const Command& c) {
        const int x0 = int(std::round(c.rect.left)), y0 = int(std::round(c.rect.top));
        const int x1 = int(std::round(c.rect.right)), y1 = int(std::round(c.rect.bottom));
        const int pen = std::max(1, c.width);
        if (x1 <= x0 || y1 <= y0)
            return;
        for (int y = std::max(top, y0); y < std::min(bottom, y1); ++y) {
            budget.poll();
            if (c.kind == Kind::Frame) {
                if (c.fill || y - y0 < pen || y1 - y <= pen)
                    span(y, x0, x1);
                else {
                    span(y, x0, x0 + pen);
                    span(y, x1 - pen, x1);
                }
            } else {
                const double rx = (x1 - x0) * .5, ry = (y1 - y0) * .5, dy = std::abs(y + .5 - y0 - ry);
                const auto radial = [&](double inset) {
                    if (ry <= dy + inset || rx <= inset)
                        return 0.;
                    const auto t = dy / (ry - inset);
                    return (rx - inset) * std::sqrt(1. - t * t);
                };
                const double cx = x0 + rx, out = radial(0), in = c.fill ? 0 : radial(pen);
                const int x = int(std::round(cx - out)), end = int(std::round(cx + out));
                span(y, x, int(std::round(cx - in)));
                span(y, int(std::round(cx + in)), end);
            }
        }
    }
    void label(const Command& c) {
        const int x = int(std::round(c.rect.left)), limit = int(std::round(c.rect.right)) - x;
        int y = int(std::round(c.rect.top));
        if (limit <= 0 || y >= bottom || c.text.empty())
            return;
        const int raw = font_height(c.font_points, font), size = raw ? std::abs(raw) : 12;
        left = std::max(left, x);
        right = std::min(right, x + limit);
        if (c.wrap)
            bottom = std::min(bottom, int(std::round(c.rect.bottom)));
        if (left >= right || y >= bottom)
            return;
        auto shape = [&](std::string_view name) {
            budget.visit((1 + name.size()) * size);
            return spiderui::rasterize_text(name.empty() ? " " : name, float(size), font.family);
        };
        auto paint = [&](const spiderui::Picture& image) {
            const int available = limit - int(image->width);
            const int origin = x + (c.alignment == 0 ? 0 : c.alignment == 2 ? available : available / 2);
            for (int row = std::max(0, top - y); row < std::min(int(image->height), bottom - y); ++row) {
                budget.visit(image->width);
                auto* bytes = image->rgba.data() + std::size_t(row) * image->width * 4;
                for (int col = std::max(0, left - origin); col < std::min(int(image->width), right - origin); ++col)
                    if (bytes[4 * col + 3] >= 128)
                        span(y + row, origin + col, origin + col + (c.bold ? 2 : 1));
            }
            y += std::max(1, int(image->height));
        };
        std::string_view rest = c.text;
        // Search only UTF-8 boundaries. Bound shaping work for very long
        // clipped labels, and allow single-glyph wrapping for CJK scripts.
        const auto max_bytes = std::max<std::size_t>(64, std::size_t(limit) * 16 / size + 64);
        while (!rest.empty() && y < bottom) {
            budget.poll();
            auto end = std::min(rest.size(), max_bytes);
            if (c.wrap)
                end = std::min(end, rest.find_first_of("\r\n"));
            while (end < rest.size() && end && (std::uint8_t(rest[end]) & 0xc0) == 0x80)
                --end;
            auto line = shape(rest.substr(0, end));
            auto count = end;
            if (int(line->width) > limit || (!c.wrap && end < rest.size())) {
                std::vector<std::size_t> boundaries{0};
                for (std::size_t i = 1; i <= end; ++i)
                    if (i == end || (std::uint8_t(rest[i]) & 0xc0) != 0x80)
                        boundaries.push_back(i);
                auto clipped = [&](std::size_t n) {
                    if (c.wrap)
                        return shape(rest.substr(0, n));
                    return shape(std::string(rest.substr(0, n)) + "\xe2\x80\xa6");
                };
                std::size_t lo = 0, hi = boundaries.size();
                while (lo + 1 < hi) {
                    const auto mid = (lo + hi) / 2;
                    if (int(clipped(boundaries[mid])->width) <= limit)
                        lo = mid;
                    else
                        hi = mid;
                }
                count = boundaries[lo];
                if (c.wrap && count < end) {
                    const auto space = rest.substr(0, count).find_last_of(" \t");
                    if (space != std::string_view::npos && space)
                        count = space;
                    if (!count && end)
                        count = boundaries[1];
                }
                line = clipped(count);
            }
            paint(line);
            if (!c.wrap)
                break;
            rest.remove_prefix(count);
            while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t'))
                rest.remove_prefix(1);
            const bool cr = rest.starts_with('\r');
            if (cr)
                rest.remove_prefix(1);
            if (rest.starts_with('\n'))
                rest.remove_prefix(1);
        }
    }
    void draw(const Command& c) {
        clip(c.clip.value_or(Rect{0, 0, double(width), double(height)}));
        if (left >= right || top >= bottom)
            return;
        color = c.color;
        switch (c.kind) {
        case Kind::Line:
        case Kind::Polyline:
            for (std::size_t i = 1; i < c.points.size(); ++i)
                line(c.points[i - 1], c.points[i], std::max(1, c.width), c.kind == Kind::Line && !c.raw_line);
            break;
        case Kind::Polygon:
            polygon(c.points);
            break;
        case Kind::Frame:
        case Kind::Ellipse:
            shape(c);
            break;
        case Kind::Text:
            label(c);
            break;
        }
    }
};
}  // namespace
#endif
DocumentData rasterize(const Page& page, const ScorePageFont& selected, Budget& budget) {
    budget.poll();
    validate_font(selected);
#ifndef RETAS_HAS_PLATFORM_TEXT
    (void)page;
    throw std::runtime_error("Score page rendering requires the optional platform font backend");
#else
    const auto w = page.layout.width, h = page.layout.height;
    const auto pixels = std::uint64_t(w) * h;
    const auto tile_count = std::uint64_t((w + 255) / 256) * ((h + 255) / 256);
    budget.allocate(pixels * 4 + tile_count * (256ull * 256 * 4 + 128));
    budget.visit(pixels);
    const auto coordinate = [](double v) {
        if (!std::isfinite(v) || std::abs(v) > 1000000)
            throw std::invalid_argument("Score drawing coordinate exceeds bounded page profile");
    };
    // Admit the entire command stream before starting the font backend.
    for (const auto& c : page.commands) {
        budget.visit(c.points.size() + 1);
        for (const auto& p : c.points) {
            coordinate(p.x);
            coordinate(p.y);
        }
        for (auto v : {c.rect.left, c.rect.top, c.rect.right, c.rect.bottom})
            coordinate(v);
        if (c.clip)
            for (auto v : {c.clip->left, c.clip->top, c.clip->right, c.clip->bottom})
                coordinate(v);
        if (c.width < 0 || c.width > 4096)
            throw std::invalid_argument("Invalid score stroke width");
        if (c.kind == Kind::Line || c.kind == Kind::Polyline) {
            for (std::size_t i = 1; i < c.points.size(); ++i)
                budget.visit(std::uint64_t(std::max(std::abs(c.points[i].x - c.points[i - 1].x),
                                                    std::abs(c.points[i].y - c.points[i - 1].y)) +
                                           2) *
                             std::max(1, c.width));
        } else if (c.kind == Kind::Polygon) {
            double l = w, t = h, r = 0, b = 0;
            for (const auto& p : c.points) {
                l = std::min(l, p.x);
                t = std::min(t, p.y);
                r = std::max(r, p.x);
                b = std::max(b, p.y);
            }
            budget.visit(std::uint64_t(std::max(0., std::min(double(w), r) - std::max(0., l))) *
                         std::uint64_t(std::max(0., std::min(double(h), b) - std::max(0., t))));
        } else if (c.kind != Kind::Text) {
            const auto rw = std::abs(c.rect.right - c.rect.left), rh = std::abs(c.rect.bottom - c.rect.top);
            budget.visit(c.fill ? std::uint64_t(rw * rh) : std::uint64_t(2 * (rw + rh) + 4));
        }
        if (c.kind == Kind::Text) {
            const int raw = font_height(c.font_points, selected), px = raw ? std::abs(raw) : 12;
            if (px > 8192)
                throw std::length_error("Score font pixel size outside1..8192");
            budget.allocate(std::uint64_t(c.text.size()) * px * px * 4);
            budget.visit(std::uint64_t(c.text.size()) * px);
        }
    }
    Painter image(w, h, selected, budget);
    for (const auto& c : page.commands) {
        budget.poll();
        image.draw(c);
    }
    budget.poll();
    auto document = make_document(w, h, 32, 144);
    document.layers[0].common.name = Bytes{0xb9, 0xe2, 0xd5, 0xa4, 0xc6, 0xd5, 0xcd, 0xa8, 0xcd, 0xbc, 0xb2, 0xe3};
    document.layers[0].planes[0].common.name = Bytes{0xb9, 0xe2, 0xd5, 0xa4, 0xc6, 0xbd, 0xc3, 0xe6};
    for (auto* c : {&document.layers[0].common, &document.layers[0].planes[0].common}) {
        c->flags = {0, 1, 1, 0, 0};
        for (auto& p : c->position)
            p = {0, -1, 0};
    }
    document.base.lengths[2].value = w / 2;
    document.base.lengths[3].value = h / 2;
    auto& raster = *document.layers[0].planes[0].raster;
    // 681120 copies BGR without alpha blending; logical samples become opaque.
    // Fresh edge padding remains native white/alpha0, independently of glyphs.
    for (int ty = 0; ty < h; ty += 256)
        for (int tx = 0; tx < w; tx += 256) {
            budget.poll();
            auto tile = std::make_shared<Bytes>(256 * 256 * 4, 255);
            for (std::size_t i = 3; i < tile->size(); i += 4)
                (*tile)[i] = 0;
            for (int y = ty; y < std::min(h, ty + 256); ++y) {
                budget.poll();
                const auto* row = image.pixels.data() + std::size_t(y) * w;
                for (int x = tx; x < std::min(w, tx + 256); ++x) {
                    const auto at = std::size_t((y - ty) * 256 + x - tx) * 4;
                    const auto p = row[x];
                    (*tile)[at] = std::uint8_t(p >> 16);
                    (*tile)[at + 1] = std::uint8_t(p >> 8);
                    (*tile)[at + 2] = std::uint8_t(p);
                    (*tile)[at + 3] = 255;
                }
            }
            raster.tiles.emplace(TileCoord{tx / 256, ty / 256}, std::move(tile));
        }
    return document;
#endif
}
}  // namespace retas::score_page_detail
