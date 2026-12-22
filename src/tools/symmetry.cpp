#include "symmetry.hpp"
#include "../studio/project/stroke_surface.hpp"
#include "retas/operations.hpp"
#include <cmath>
#include <numbers>

namespace retas::studio {
namespace {
Rect cover(Rect a, Rect b) {
    if (!a.width)
        return b;
    if (!b.width)
        return a;
    const int x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, std::max(a.x + a.width, b.x + b.width) - x, std::max(a.y + a.height, b.y + b.height) - y};
}
}  // namespace
SymmetryStroke::Packet SymmetryStroke::transform(Packet v, unsigned i) const {
    if (!i)
        return v;
    auto c = guide_.copy({v.s.client.x, v.s.client.y}, i);
    v.s.client = {c.x, c.y};
    auto a = guide_.points.front();
    auto angle = v.axes.rotation * std::numbers::pi / 180.;
    auto z = guide_.copy({a.x + std::cos(angle), a.y + std::sin(angle)}, i);
    v.axes.rotation = std::atan2(z.y - a.y, z.x - a.x) * 180. / std::numbers::pi;
    auto tilt = guide_.copy({a.x + v.axes.tilt_x, a.y + v.axes.tilt_y}, i);
    v.axes.tilt_x = tilt.x - a.x;
    v.axes.tilt_y = tilt.y - a.y;
    return v;
}
SymmetryStroke::SymmetryStroke(const Document& original, const StrokeOptions& o, VectorBrushStrokeSample at,
                               PenAxes axes, std::shared_ptr<StrokeSurface> surface)
    : options_(o), guide_(*o.guide) {
    options_.guide.reset();
    Drawing item;
    item.id = 1;
    item.document = std::make_shared<Document>(original.data);
    auto& d = *item.document;
    d.set_history_limit(1);
    d.region_selection = original.region_selection;
    d.vector_indication_active = original.vector_indication_active;
    d.application_vector_selection_flags = original.application_vector_selection_flags;
    d.publish_attached_temporary_layers(original.attached_temporary_layers());
    working_.active_ = item.id;
    working_.drawings_.push_back(std::move(item));
    if (surface && surface->base)
        base_ = surface->base;
    else {
        PreviewOptions opts;
        opts.drawing_vector_antialias = o.live_antialias;
        opts.retain_edit_buffers = true;
        base_ = std::make_shared<PreviewScene>(original.data, nullptr, nullptr, opts);
    }
    input_.push_back({at, axes});
    for (unsigned i = 0; i < guide_.divisions; ++i) {
        auto p = transform(input_.front(), i);
        auto private_surface = std::make_shared<StrokeSurface>();
        private_surface->base = base_;
        if (surface)
            private_surface->index = surface->index;
        arms_.push_back(std::make_unique<Gesture>(working_, options_, p.s, p.axes, std::move(private_surface)));
    }
    last_.resize(arms_.size());
}
void SymmetryStroke::feed(VectorBrushStrokeSample s, PenAxes axes) {
    input_.push_back({s, axes});
    for (unsigned i = 0; i < arms_.size(); ++i) {
        auto v = transform(input_.back(), i);
        arms_[i]->feed(v.s, v.axes);
    }
}
std::optional<Patch> SymmetryStroke::preview() {
    std::map<TileCoord, Rect> cells;
    bool updated = false;
    for (std::size_t i = 0; i < arms_.size(); ++i) {
        auto next = arms_[i]->preview();
        if (next) {
            last_[i] = std::move(next);
            updated = true;
        }
        if (!last_[i])
            continue;
        auto& p = *last_[i];
        if (!p.tiles.empty()) {
            for (auto& [at, t] : p.tiles)
                cells[at] = cover(cells[at], t->area);
        } else if (p.area.width > 0) {
            auto b = p.area;
            const int n = Raster::tile_side;
            for (int y = b.y / n; y <= (b.y + b.height - 1) / n; ++y)
                for (int x = b.x / n; x <= (b.x + b.width - 1) / n; ++x) {
                    auto l = std::max(x * n, b.x), t = std::max(y * n, b.y);
                    auto r = std::min((x + 1) * n, b.x + b.width), bottom = std::min((y + 1) * n, b.y + b.height);
                    cells[{x, y}] = cover(cells[{x, y}], {l, t, r - l, bottom - t});
                }
        }
    }
    if (!updated || cells.empty())
        return {};
    Patch result;
    for (auto& [at, b] : cells) {
        auto base = base_->render_layers(b);
        auto tile = std::make_shared<TilePatch>(TilePatch{b, base.pixels()});
        for (auto& p : last_)
            if (p) {
                Rect region = p->area;
                const auto* pixels = &p->pixels;
                if (!p->tiles.empty()) {
                    auto it = p->tiles.find(at);
                    if (it == p->tiles.end())
                        continue;
                    region = it->second->area;
                    pixels = &it->second->pixels;
                }
                if (pixels->empty())
                    continue;
                int y0 = std::max(region.y, b.y), x0 = std::max(region.x, b.x);
                for (int y = y0; y < std::min(b.y + b.height, region.y + region.height); ++y)
                    for (int x = x0; x < std::min(b.x + b.width, region.x + region.width); ++x) {
                        const auto v = pixels->at(std::size_t(y - region.y) * region.width + x - region.x);
                        auto offset = std::size_t(y - b.y) * b.width + x - b.x;
                        if (v != base.pixels()[offset])
                            tile->pixels[offset] = v;
                    }
            }
        result.tiles[at] = std::move(tile);
        result.area = cover(result.area, b);
    }
    return result;
}
bool SymmetryStroke::finish(Document& owner, VectorBrushStrokeSample up, PenAxes axes, std::optional<Patch>* out) {
    // Commit in stroke order on the worker to respect overlap, destination
    // alpha, wet feedback and vector identity allocation at the symmetry axis.
    auto first = std::move(arms_.front());
    arms_.clear();
    std::optional<Patch> damage;
    bool changed = first->finish(up, &damage, axes);
    Rect total = damage ? damage->area : Rect{};
    for (auto& p : last_)
        if (p)
            total = cover(total, p->area);
    for (unsigned i = 1; i < guide_.divisions; ++i) {
        if (options_.cancellation.stop_requested())
            throw std::runtime_error("fill.cancelled");
        auto v = transform(input_.front(), i);
        Gesture g(working_, options_, v.s, v.axes);
        for (std::size_t j = 1; j < input_.size(); ++j) {
            v = transform(input_[j], i);
            g.feed(v.s, v.axes);
        }
        v = transform({up, axes}, i);
        changed |= g.finish(v.s, &damage, v.axes);
        if (damage)
            total = cover(total, damage->area);
    }
    if (!changed)
        return false;
    auto& completed = working_.active().document->data;
    if (out && total.width && total.height) {
        PreviewOptions opts;
        opts.drawing_vector_antialias = options_.live_antialias;
        PreviewScene result(completed, nullptr, nullptr, opts);
        Patch all;
        all.area = total;
        const int n = Raster::tile_side;
        for (int y = total.y / n; y <= (total.y + total.height - 1) / n; ++y)
            for (int x = total.x / n; x <= (total.x + total.width - 1) / n; ++x) {
                auto l = std::max(x * n, total.x), t = std::max(y * n, total.y);
                auto r = std::min((x + 1) * n, total.x + total.width),
                     b = std::min((y + 1) * n, total.y + total.height);
                auto box = Rect{l, t, r - l, b - t};
                all.tiles[{x, y}] = std::make_shared<TilePatch>(TilePatch{box, result.render_layers(box).pixels()});
            }
        *out = std::move(all);
    }
    owner.transact(
        "@studioTools.ruler.symmetry", [&](auto& d) { d = std::move(completed); }, HistorySelection::PreserveCurrent);
    return true;
}
}  // namespace retas::studio
