#include "retas/capacity.hpp"
#include "reference.hpp"
#include "taper.hpp"
#include "vector_ink.hpp"
#include "../vector/drawing_index.hpp"
#include "../../canvas/process.hpp"
#include "../../canvas/layer_composite.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace retas::brush {
namespace {
constexpr int side = ReferenceTiles::side;
using Byte = std::uint8_t;
struct RGBA {
    Byte r{}, g{}, b{}, a{};
};
RGBA get(const Mask& t, int i) {
    return {t.tones[3 * i], t.tones[3 * i + 1], t.tones[3 * i + 2], t.pixels[i]};
}
void set(Mask& t, int i, RGBA c) {
    t.tones[3 * i] = c.r;
    t.tones[3 * i + 1] = c.g;
    t.tones[3 * i + 2] = c.b;
    t.pixels[i] = c.a;
}
bool near(RGBA sample, RGBA seed, int limit) {
    if (sample.a <= limit && seed.a <= limit)
        return true;
    return std::abs(sample.a - seed.a) <= limit && std::abs(sample.r - seed.r) <= limit &&
           std::abs(sample.g - seed.g) <= limit && std::abs(sample.b - seed.b) <= limit;
}
bool selected(const Stroke& s, int x, int y) {
    if (!s.clip.width)
        return true;
    if (!s.clip.contains(x, y))
        return false;
    return !s.stencil || s.stencil->pixels[std::size_t(y - s.clip.y) * s.clip.width + x - s.clip.x];
}
// Cull outside pieces before subdividing. A long diagonal or a large handle
// passing one small tile must not cost work proportional to its full length.
template <class F> void trace(VectorPoint a, VectorPoint b, VectorPoint c, const F& dot, int depth = 0) {
    if (std::max({a.x, b.x, c.x}) < 0 || std::min({a.x, b.x, c.x}) >= side || std::max({a.y, b.y, c.y}) < 0 ||
        std::min({a.y, b.y, c.y}) >= side)
        return;
    auto half = [](VectorPoint p, VectorPoint q) { return VectorPoint{(p.x + q.x) * .5, (p.y + q.y) * .5}; };
    const auto error = std::max(std::abs(2 * b.x - a.x - c.x), std::abs(2 * b.y - a.y - c.y));
    auto n = std::max(std::abs(a.x - c.x), std::abs(a.y - c.y));
    if ((n > side || error > .5) && depth < 32) {
        auto ab = half(a, b), bc = half(b, c), mid = half(ab, bc);
        trace(a, ab, mid, dot, depth + 1);
        trace(mid, bc, c, dot, depth + 1);
        return;
    }
    const int samples = std::max(1, int(std::ceil(std::min(n, double(side)) * 2)));
    for (int i = 0; i <= samples; ++i) {
        double t = double(i) / samples;
        auto x = std::lerp(a.x, c.x, t), y = std::lerp(a.y, c.y, t);
        if (x >= 0 && x < side && y >= 0 && y < side)
            dot(int(x), int(y));
    }
}
struct Centers {
    drawing_edit::Index index;
    int x{}, y{}, w{}, h{};
    LayerAppearance appearance;
    std::vector<bool> enabled;
    explicit Centers(const Layer& layer)
        : index(layer), x(layer.common.x), y(layer.common.y), w(layer.common.width), h(layer.common.height),
          appearance(layer.appearance) {
        for (const auto& plane : layer.planes)
            enabled.push_back(plane.common.flags[1] && plane.common.opacity && vector_ink::supported(layer, plane));
    }
    void paint(Mask& image, std::int64_t left, std::int64_t top) const {
        left -= x;
        top -= y;
        if (left + side <= 0 || top + side <= 0 || left >= w || top >= h)
            return;
        auto hits = index.query(drawing_edit::grid({int(left), int(top), side, side}, 1));
        auto local = [&](VectorPoint p) { return VectorPoint{p.x / 16. - left, p.y / 16. - top}; };
        for (auto hit : hits) {
            auto& item = index.at(hit.line);
            if (!enabled.at(item.plane))
                continue;
            auto& curve = item.stroke.spans.at(hit.span);
            auto a = local(curve.start), c = local(curve.end);
            auto b = curve.linear ? VectorPoint{(a.x + c.x) * .5, (a.y + c.y) * .5} : local(curve.control);
            trace(a, b, c, [&](int px, int py) {
                auto x = left + px, y = top + py;
                if (x < 0 || y < 0 || x >= w || y >= h)
                    return;
                if (appearance.coverage(int(x), int(y)))
                    set(image, py * side + px, {0, 0, 0, 255});
            });
        }
    }
};
}  // namespace
ReferenceTiles::ReferenceTiles(const Style& s, double dpi) {
    tolerance = unsigned(std::lround(s.reference_tolerance * 255.));
    method = unsigned(s.reference_method);
    if (!s.expand_reference)
        return;
    double amount = pixels_in(s.reference_growth, s.reference_unit, dpi);
    if (!std::isfinite(amount) || std::abs(amount) > 256.)
        throw std::invalid_argument("brush.outside_growth");
    if (std::abs(amount) > 1.e-8)
        growth = int(std::copysign(std::max(1., std::round(std::abs(amount))), amount));
}
const Mask* ReferenceTiles::get(TileCoord k) const {
    auto i = tiles.find(k);
    if (i == tiles.end()) {
        if (!load)
            return nullptr;
        i = tiles.emplace(k, load(k)).first;
    }
    return i->second.get();
}
void ReferenceTiles::freeze() {
    load = {};
    std::erase_if(tiles, [](const auto& t) { return !t.second; });
}
Pixel ReferenceTiles::pixel(int x, int y) const {
    if (x < 0 || y < 0)
        return {};
    auto* t = get({x / side, y / side});
    if (!t)
        return {};
    const int i = (y % side) * side + x % side;
    return Pixel::rgba8(t->tones[i * 3], t->tones[i * 3 + 1], t->tones[i * 3 + 2], t->pixels[i]);
}
std::shared_ptr<ReferenceTiles> capture_references(const DocumentData& doc, const Style& style, bool filtered) {
    bool found = false;
    const auto& owner = doc.layers.at(doc.current_layer).common;
    auto view = doc;
    std::vector<Centers> centers;
    for (auto& l : view.layers) {
        if ((!filtered && (!l.appearance.reference || &l == &view.layers.at(view.current_layer))) || l.opaque ||
            !l.common.opacity || !l.common.flags[1] || !l.appearance.visible()) {
            l.common.flags[1] = 0;
            continue;
        }
        found = true;
        if (style.reference_center && drawing_edit::Index::supported(l)) {
            centers.emplace_back(l);
            for (auto& p : l.planes)
                if (vector_ink::supported(l, p))
                    p.common.flags[1] = 0;
        }
    }
    if (!found)
        return {};
    auto ref = std::make_shared<ReferenceTiles>(style, owner.resolution);
    ref->load = [scene = PreviewScene(view), centers = std::move(centers), x = filtered ? 0 : owner.x,
                 y = filtered ? 0 : owner.y](TileCoord k) -> Image {
        const auto left = std::int64_t(side) * k.x + x, top = std::int64_t(side) * k.y + y;
        Rect page = scene.page_bounds();
        auto l = std::max<std::int64_t>(0, left), t = std::max<std::int64_t>(0, top);
        auto r = std::min<std::int64_t>(page.width, left + side), b = std::min<std::int64_t>(page.height, top + side);
        if (l >= r || t >= b)
            return {};
        auto tile = std::make_shared<Mask>();
        tile->width = tile->height = side;
        tile->pixels.resize(side * side);
        tile->tones.resize(side * side * 3);
        auto input = scene.render_layers({int(l), int(t), int(r - l), int(b - t)});
        for (auto v = t; v < b; ++v)
            for (auto u = l; u < r; ++u) {
                auto p = input.pixel(int(u), int(v));
                if (!p.a)
                    continue;
                auto c = canvas::straight_color(p);
                set(*tile, int((v - top) * side + (u - left)), {Byte(c.r >> 8), Byte(c.g >> 8), Byte(c.b >> 8), p.a});
            }
        for (auto& group : centers)
            group.paint(*tile, left, top);
        if (std::ranges::none_of(tile->pixels, [](Byte a) { return a != 0; }))
            return {};
        return tile;
    };
    return ref;
}
void ReferenceMask::grow(const ReferenceTiles& r) {
    const int w = box_.width, h = box_.height;
    if (r.method == 2 && r.growth > 0) {
        // A moving front may climb the near side of a line, never descend
        // its far side. Queue only the new frontier on subsequent rounds.
        auto visit = [&](std::size_t i, std::size_t j) {
            if (state_[j] == 2 || state_[j] == 3 || alpha_[j] < alpha_[i])
                return;
            queue_.push_back(j);
            state_[j] = 2;
        };
        std::size_t start = 0;
        for (int distance = 0; distance < r.growth && start < queue_.size(); ++distance) {
            auto end = queue_.size();
            while (start < end) {
                auto i = queue_[start++];
                if (i % w)
                    visit(i, i - 1);
                if (i % w + 1 < std::size_t(w))
                    visit(i, i + 1);
                if (i >= std::size_t(w))
                    visit(i, i - w);
                if (i + w < state_.size())
                    visit(i, i + w);
            }
        }
        return;
    }
    source_.resize(state_.size());
    scaled_.resize(state_.size());
    for (std::size_t i = 0; i < state_.size(); ++i)
        source_[i] = float(state_[i] == 2);
    canvas::scale_mask(source_, scaled_, w, h, r.growth, r.method == 1);
    for (std::size_t i = 0; i < state_.size(); ++i)
        if (state_[i] != 3)
            state_[i] = scaled_[i] > 0 ? 2 : 0;
}
bool ReferenceMask::prepare(const Stroke& s, Rect footprint, double x, double y, const Raster& output) {
    const auto& refs = *s.references;
    const int pad = std::max(0, -refs.growth);
    int x0 = std::max(0, footprint.x - pad), y0 = std::max(0, footprint.y - pad);
    int x1 = int(std::min<std::int64_t>(output.width, std::int64_t(footprint.x) + footprint.width + pad));
    int y1 = int(std::min<std::int64_t>(output.height, std::int64_t(footprint.y) + footprint.height + pad));
    if (!(x >= x0 && y >= y0 && x < x1 && y < y1) || !selected(s, int(x), int(y))) {
        box_ = {};
        return true;
    }
    box_ = {x0, y0, x1 - x0, y1 - y0};
    const int sx = int(x), sy = int(y), w = box_.width, h = box_.height;
    auto tile = refs.get({sx / side, sy / side});
    RGBA seed = tile ? get(*tile, sy % side * side + sx % side) : RGBA{};
    const bool clear = seed.a <= refs.tolerance;
    std::size_t n = std::size_t(w) * h;
    if (n > capacity::bytes / 16)
        throw std::length_error("brush.reference_area");
    // 0 barrier, 1 reachable colour, 2 visited and 3 outside the selection.
    state_.assign(n, clear ? 1 : 0);
    bool need_density = refs.growth > 0 && refs.method == 2;
    if (need_density)
        alpha_.assign(n, 0);
    bool have_lines = false;
    for (int ty = y0 / side; ty <= (y1 - 1) / side; ++ty)
        for (int tx = x0 / side; tx <= (x1 - 1) / side; ++tx) {
            auto* src = refs.get({tx, ty});
            if (!src)
                continue;
            const auto l = std::max(x0, tx * side), t = std::max(y0, ty * side);
            const auto r = std::min(x1, tx * side + side), b = std::min(y1, ty * side + side);
            for (int v = t; v < b; ++v) {
                auto at = std::size_t(v - y0) * w + l - x0;
                int q = v % side * side + l % side;
                for (int u = l; u < r; ++u, ++q, ++at) {
                    if (!src->pixels[q])
                        continue;
                    have_lines = true;
                    if (need_density)
                        alpha_[at] = src->pixels[q];
                    state_[at] = near(get(*src, q), seed, int(refs.tolerance));
                }
            }
        }
    if (!have_lines && !s.clip.width && !pad)
        return false;
    if (s.clip.width)
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i)
                if (!selected(s, x0 + i, y0 + j))
                    state_[std::size_t(j) * w + i] = 3;
    // Grow runs rather than individual neighbours. A diagonal point contact
    // is a wall. Images consulted while filling are read-only.
    queue_.clear();
    const bool frontier = need_density;
    auto push = [&](int ix, int iy) {
        auto row = state_.data() + std::size_t(iy) * w;
        int l = ix, r = ix;
        while (l && row[l - 1] == 1)
            --l;
        while (r + 1 < w && row[r + 1] == 1)
            ++r;
        std::fill(row + l, row + r + 1, Byte{2});
        queue_.push_back(std::size_t(iy) * w + l);
        queue_.push_back(std::size_t(iy) * w + r);
        return r;
    };
    push(sx - x0, sy - y0);
    for (std::size_t i = 0; i < queue_.size(); i += 2) {
        int row = int(queue_[i] / w), l = int(queue_[i] % w), r = int(queue_[i + 1] % w);
        for (int v : {row - 1, row + 1})
            if (v >= 0 && v < h) {
                auto* row = state_.data() + std::size_t(v) * w;
                for (int u = l; u <= r; ++u)
                    if (row[u] == 1)
                        u = push(u, v);
            }
    }
    if (frontier) {
        queue_.clear();
        for (std::size_t i = 0; i < n; ++i)
            if (state_[i] == 2) {
                if ((i % w && state_[i - 1] == 0) || (i % w + 1 < std::size_t(w) && state_[i + 1] == 0) ||
                    (i >= std::size_t(w) && state_[i - w] == 0) || (i + w < n && state_[i + w] == 0))
                    queue_.push_back(i);
            }
    }
    if (refs.growth)
        grow(refs);
    return true;
}
}  // namespace retas::brush
