#include "transform_art.hpp"
#include "../drawing_planes.hpp"
#include "../../canvas/parallel.hpp"
#include "retas/brush/engine.hpp"
#include "retas/fill.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>

namespace retas::studio {
namespace {
using Point = ContinuousViewPoint;
void poll(const std::stop_token& stop) {
    if (stop.stop_requested())
        throw std::runtime_error("transform.cancelled");
}
Rect clipped_bounds(std::span<const Point> corners, const Homography& transform, int width, int height) {
    double l = width, t = height, r = 0, b = 0;
    for (auto corner : corners) {
        auto p = transform.map(corner);
        l = std::min(l, p.x);
        r = std::max(r, p.x);
        t = std::min(t, p.y);
        b = std::max(b, p.y);
    }
    if (!(l < r && t < b))
        return {};
    const auto x = int(std::max(0., std::floor(l))), y = int(std::max(0., std::floor(t)));
    return {x, y, int(std::min(double(width), std::ceil(r))) - x, int(std::min(double(height), std::ceil(b))) - y};
}
bool selected(const RegionSelection& sel, const Rect& bounds, Point p) {
    if (p.x < bounds.x || p.y < bounds.y || p.x >= double(bounds.x) + bounds.width ||
        p.y >= double(bounds.y) + bounds.height || p.x < INT_MIN || p.y < INT_MIN || p.x >= double(INT_MAX) + 1 ||
        p.y >= double(INT_MAX) + 1)
        return false;
    return sel.contains_document(int(std::floor(p.x)), int(std::floor(p.y)));
}
RegionSelection transform_mask(const DocumentData& d, const RegionSelection& before, const Homography& h,
                               const Homography& inverse, std::span<const Point> outline, std::stop_token stop) {
    const auto w = d.base.width(), height = d.base.height();
    const auto b = clipped_bounds(outline, h, w, height);
    if (b.width <= 0 || b.height <= 0)
        throw std::invalid_argument("transform.outside");
    const auto source = before.document_bounds();
    auto result = std::make_shared<BinaryMask>(w, height);
    const bool rectangle =
        before.state == SelectionLayerState::Rectangle || before.state == SelectionLayerState::FullPlane;
    for (int y = b.y; y < b.y + b.height; ++y) {
        poll(stop);
        auto contains = [&](int x) {
            auto p = inverse.project({x + .5, y + .5});
            return p && selected(before, source, *p);
        };
        if (rectangle) {
            // A perspective-mapped rectangle is convex on the visible side
            // of the horizon. Each row therefore contains at most one run.
            int left = b.x, right = b.x + b.width;
            while (left < right && !contains(left))
                ++left;
            while (right > left && !contains(right - 1))
                --right;
            result->set_span(y, left, right);
        } else {
            for (int x = b.x; x < b.x + b.width; ++x)
                if (auto p = inverse.project({x + .5, y + .5}); p && selected(before, source, *p))
                    result->set_coverage(x, y, before.coverage_document(int(std::floor(p->x)), int(std::floor(p->y))));
        }
    }
    auto extent = result->extent(b);
    if (extent.width <= 0 || extent.height <= 0)
        throw std::invalid_argument("transform.outside");
    RegionSelection next{SelectionLayerState::Mask, extent, {}, std::move(result), {w, height}};
    next.carrier_dpi = d.base.dpi;
    next.vector_flags = before.vector_flags;
    return next;
}
// Each native sample belongs to exactly one source patch. Bounding the
// projection of the occupied parts avoids scanning an entire 8x plane for
// a few lines. Overlapping projections still use the same inverse map.
constexpr int side = Raster::tile_side;
constexpr int patch = 32, across = side / patch;
struct Projection {
    Rect source, target;
    const Bytes* pixels;
    bool covered;
};
struct Destination {
    TileCoord key;
    std::vector<Projection> pieces;
    RasterTile result;
};
void extend(Rect& box, int left, int right, int y) {
    if (!box.width)
        box = {left, y, right - left, 1};
    else {
        const auto end = std::max(box.x + box.width, right);
        box.x = std::min(box.x, left);
        box.width = end - box.x;
        box.height = y + 1 - box.y;
    }
}
struct RasterTransform {
    const Raster& source;
    const RegionSelection& selection;
    Rect region, target;
    Homography to_document, forward, inverse, to_source;
    int pitch;
    bool duplicate, white_key;
    std::stop_token stop;

    // A projective horizon can cross a box enclosing a nonrectangular
    // selection. Restrict that fallback to the actual projected hull.
    void enqueue(std::map<TileCoord, Destination>& jobs, Rect ink, const Bytes& pixels, bool covered) const {
        const double l = ink.x, t = ink.y, r = l + ink.width, b = t + ink.height;
        const Quadrilateral corners{{{l, t}, {r, t}, {r, b}, {l, b}}};
        auto box = target;
        if (std::ranges::all_of(corners, [&](auto p) { return forward.weight(p) > 0; }))
            box = clipped_bounds(corners, forward, source.width, source.height);
        const int x0 = std::max(box.x, target.x), y0 = std::max(box.y, target.y);
        const int x1 = std::min(box.x + box.width, target.x + target.width);
        const int y1 = std::min(box.y + box.height, target.y + target.height);
        if (x0 >= x1 || y0 >= y1)
            return;
        for (int tx = x0 / side; tx <= (x1 - 1) / side; ++tx) {
            poll(stop);
            for (int ty = y0 / side; ty <= (y1 - 1) / side; ++ty) {
                const int x = std::max(x0, tx * side), y = std::max(y0, ty * side);
                Rect clip{x, y, std::min(x1, (tx + 1) * side) - x, std::min(y1, (ty + 1) * side) - y};
                auto& job = jobs[{tx, ty}];
                job.key = {tx, ty};
                job.pieces.push_back({ink, clip, &pixels, covered});
            }
        }
    }
    void collect(std::map<TileCoord, Destination>& jobs, Raster& out) const {
        const bool rectangle =
            selection.state == SelectionLayerState::Rectangle || selection.state == SelectionLayerState::FullPlane;
        for (const auto& [key, tile] : source.tiles) {
            poll(stop);
            if (key.x < 0 || key.y < 0 || std::int64_t(key.x) * side >= source.width ||
                std::int64_t(key.y) * side >= source.height || !tile || tile.byte_size() != source.tile_bytes())
                throw std::invalid_argument("transform.unsupported");
            const int left = key.x * side, top = key.y * side;
            const int w = std::min(side, source.width - left), h = std::min(side, source.height - top);
            const auto lo = to_document.map({left + .5, top + .5});
            const auto hi = to_document.map({left + w - .5, top + h - .5});
            if (hi.x < region.x || hi.y < region.y || lo.x >= double(region.x) + region.width ||
                lo.y >= double(region.y) + region.height)
                continue;
            const bool covered = rectangle && selected(selection, region, lo) && selected(selection, region, hi);
            const auto& bytes = *tile;
            Bytes* cleared{};
            auto writable = [&]() -> Bytes& {
                if (!cleared) {
                    auto& block = out.tiles.at(key);
                    block = std::make_shared<Bytes>(bytes);
                    cleared = block.get();
                }
                return *cleared;
            };
            std::array<Rect, across * across> ink{};
            for (int y = 0; y < h; ++y) {
                auto* row = ink.data() + y / patch * across;
                if (source.depth == 1) {
                    const unsigned first = (0xffu << (8 - pitch)) & 0xffu;
                    for (int x = 0; x < w; x += 8) {
                        const auto offset = (y * side + x) / 8;
                        auto bits = bytes[offset];
                        if (!bits)
                            continue;
                        if (!covered || x + 8 > w)
                            for (int i = 0; i < 8; i += pitch)
                                if (x + i >= w ||
                                    !selected(selection, region, to_document.map({left + x + i + .5, top + y + .5})))
                                    bits &= ~(first >> i);
                        if (!bits)
                            continue;
                        if (!duplicate)
                            writable()[offset] &= ~bits;
                        extend(row[x / patch], left + x + std::countl_zero(bits), left + x + 8 - std::countr_zero(bits),
                               top + y);
                    }
                } else {
                    const int stride = source.depth / 8;
                    for (int x = 0; x < w; ++x) {
                        const int off = (y * side + x) * stride;
                        const auto* sample = bytes.data() + off;
                        const int alpha = stride == 4 ? 3 : 6;
                        const bool visible = sample[alpha] || (stride == 8 && sample[7]);
                        if (!visible &&
                            (duplicate || std::all_of(sample, sample + alpha, [](auto v) { return v == 255; })))
                            continue;
                        if (!covered && !selected(selection, region, {lo.x + x, lo.y + y}))
                            continue;
                        // Clear hidden RGB and keyed white as well. Only the
                        // visible source samples can paint a destination.
                        if (!duplicate) {
                            auto dst = writable().data() + off;
                            std::fill_n(dst, alpha, 255);
                            std::fill(dst + alpha, dst + stride, 0);
                        }
                        if (visible &&
                            !(white_key && std::all_of(sample, sample + alpha, [](auto v) { return v == 255; })))
                            extend(row[x / patch], left + x, left + x + 1, top + y);
                    }
                }
            }
            for (const auto& cell : ink)
                if (cell.width)
                    enqueue(jobs, cell, bytes, covered);
        }
    }
    void render(Destination& job, const Raster& cleared) const {
        const int left = job.key.x * side, top = job.key.y * side;
        const auto existing = cleared.tiles.find(job.key);
        Raster color(std::min(side, source.width - left), std::min(side, source.height - top), source.depth);
        if (source.depth != 1 && existing != cleared.tiles.end())
            color.tiles[{0, 0}] = existing->second;
        Bytes* bits{};
        for (const auto& piece : job.pieces) {
            const auto [l, t, w, h] = piece.source;
            const auto [x0, y0, width, height] = piece.target;
            for (int y = y0; y < y0 + height; ++y) {
                poll(stop);
                for (int x = x0; x < x0 + width; ++x) {
                    const Point at{x + .5, y + .5};
                    auto q = inverse.project(at);
                    if (!q || q->x < l || q->x >= l + w || q->y < t || q->y >= t + h)
                        continue;
                    const int sx = int(q->x), sy = int(q->y);
                    if (!piece.covered) {
                        auto p = to_source.project(at);
                        if (!p || !selected(selection, region, *p))
                            continue;
                    }
                    if (source.depth == 1) {
                        const int off = ((sy % side) * side + sx % side) / 8;
                        if (!((*piece.pixels)[off] & (128u >> (sx % 8))))
                            continue;
                        if (!bits) {
                            job.result = existing != cleared.tiles.end() ? std::make_shared<Bytes>(*existing->second)
                                                                         : std::make_shared<Bytes>(source.tile_bytes());
                            bits = job.result.get();
                        }
                        (*bits)[((y - top) * side + x - left) / 8] |= 128u >> (x % 8);
                    } else {
                        auto pixel = source.pixel(sx, sy);
                        if (!pixel.a || (white_key && pixel.r == 65535 && pixel.g == 65535 && pixel.b == 65535))
                            continue;
                        if (pixel.a != 65535)
                            pixel = over(color.pixel(x - left, y - top), pixel);
                        color.set_pixel(x - left, y - top, pixel);
                    }
                }
            }
        }
        if (!color.tiles.empty())
            job.result = std::move(color.tiles.begin()->second);
    }
};

// Clear selected pixels in a private copy, then read only the frozen source.
// Each job owns exactly one destination tile until all workers have joined.
bool transform_pixels(const Layer& owner, Plane& plane, const RegionSelection& sel, const Homography& h,
                      std::span<const Point> hull, std::stop_token stop, bool duplicate) {
    const auto source = *plane.raster;
    const auto scale = line_bitmap_scale(owner, plane);
    if (!scale && !source.can_edit())
        throw std::invalid_argument("transform.unsupported");
    const auto pitch = int(std::max(1u, scale));
    const auto from_document =
        Homography::scale(pitch, pitch) * Homography::translate(-double(owner.common.x), -double(owner.common.y));
    const auto to_document = from_document.inverse();
    const auto to_source = h.inverse() * to_document;
    const auto target = clipped_bounds(hull, from_document * h, source.width, source.height);
    if (target.width <= 0 || target.height <= 0)
        throw std::invalid_argument("transform.outside");
    RasterTransform operation{source,
                              sel,
                              sel.document_bounds(),
                              target,
                              to_document,
                              from_document * h * to_document,
                              from_document * to_source,
                              to_source,
                              pitch,
                              duplicate,
                              plane.common.opacity_mode == 5,
                              stop};
    auto& out = *plane.raster;
    std::map<TileCoord, Destination> planned;
    operation.collect(planned, out);
    std::vector<Destination*> jobs;
    jobs.reserve(planned.size());
    for (auto& [_, job] : planned)
        jobs.push_back(&job);
    canvas::parallel_tiles(jobs.size(), true, {}, [&](auto i) { operation.render(*jobs[i], out); });
    for (auto* job : jobs)
        if (job->result)
            out.tiles[job->key] = std::move(job->result);
    if (source.depth == 1)
        out.prune_empty();
    else
        out.optimize_storage();
    if (out.same_pixels(source))
        return false;
    plane.pixels_changed = plane.raster_modified = true;
    plane.ink.reset();
    return true;
}
}  // namespace
std::vector<std::size_t> transform_planes(const DocumentData& d) {
    const auto* current = d.active_plane();
    if (!current || d.unrestored_external_content)
        throw std::invalid_argument("transform.unsupported");
    const auto& layer = d.layers.at(d.current_layer);
    if (layer.opaque || layer.common.flags[0] || !layer.common.flags[1] || current->opaque ||
        current->common.flags[0] || !current->common.flags[1])
        throw std::invalid_argument("transform.locked");
    if (layer.common.resolution != d.base.dpi)
        throw std::invalid_argument("transform.unsupported");
    std::vector<std::size_t> result;
    for (std::size_t j = 0; j < layer.planes.size(); ++j) {
        auto& p = layer.planes[j];
        if (&p != current && (!current->common.flags[2] || !p.common.flags[2]))
            continue;
        if (p.opaque || p.common.flags[0] || !p.common.flags[1])
            continue;
        const bool vector = d.dga && (layer.family == 0x22100000 || layer.family == 0x24400000) &&
                            (p.family == 0x21210001 || p.family == 0x21220001);
        const bool raster = p.raster && p.raster->can_edit() && p.raster->resolution == d.base.dpi;
        if (!vector && !raster && !line_bitmap_scale(layer, p))
            throw std::invalid_argument("transform.unsupported");
        result.push_back(j);
    }
    return result;
}
TransformedArt transform_art(DocumentData data, const RegionSelection& area, const Homography& h,
                             std::stop_token stop) {
    poll(stop);
    ArtTargets targets{{std::size_t(data.current_layer), transform_planes(data)}};
    return transform_checked_art(std::move(data), area, area, h, targets, false, stop);
}
TransformedArt transform_checked_art(DocumentData data, const RegionSelection& area, const RegionSelection& live,
                                     const Homography& h, const ArtTargets& targets, bool keep, std::stop_token stop,
                                     bool duplicate, const LinePlans& prepared) {
    poll(stop);
    if (targets.empty())
        throw std::invalid_argument("transform.locked");
    const auto outline = TransformBox::outline(area);
    if (outline.empty())
        throw std::invalid_argument("selection.first");
    if (h == Homography{})
        return {std::move(data), live, false};
    auto selected_area = keep ? live : transform_mask(data, area, h, h.inverse(), outline, stop);
    selected_area.vector_flags = live.vector_flags;
    bool changed = false;
    std::map<std::size_t, ProjectedStrokes> strokes;
    auto initial = data.current_layer;
    for (const auto& [i, planes] : targets) {
        poll(stop);
        data.current_layer = int(i);
        auto& owner = data.layers.at(i);
        if (owner.opaque || owner.common.flags[0] || !owner.common.flags[1] || !owner.appearance.visible() ||
            owner.appearance.lock_alpha)
            throw std::invalid_argument("transform.locked");
        std::vector<std::size_t> vectors;
        for (auto j : planes) {
            auto& p = owner.planes.at(j);
            if (p.opaque || p.common.flags[0] || !p.common.flags[1])
                throw std::invalid_argument("transform.locked");
            if (!p.raster)
                vectors.push_back(j);
            else
                changed |= transform_pixels(owner, p, area, h, outline, stop, duplicate);
        }
        if (!vectors.empty()) {
            const auto ready = prepared.find(i);
            changed |= transform_lines(data, vectors, area, h, stop, duplicate,
                                       ready == prepared.end() ? nullptr : ready->second.get(),
                                       ready == prepared.end() ? nullptr : &strokes[i]);
            if (auto entry = strokes.find(i); entry != strokes.end() && entry->second.empty())
                strokes.erase(entry);
        }
    }
    data.current_layer = initial;
    poll(stop);
    return {std::move(data), std::move(selected_area), changed, std::move(strokes)};
}
void publish_transform(Document& doc, TransformedArt&& update, const std::string& label) {
    if (doc.has_floating_selection() || doc.has_floating_transform() || doc.has_frame_move() ||
        doc.has_text_preview() || doc.has_vanishing_point_move())
        throw std::invalid_argument("transform.stale");
    if (!update.changed) {
        if (update.selection.mask != doc.region_selection.mask)
            doc.select_region(std::move(update.selection), label);
        return;
    }
    // The preview can outlive a successful save. Saving advances the file
    // baseline without changing the artwork generation checked at Apply.
    // Only the live document owns the bytes expected at the next write.
    update.data.original = doc.data.original;
    update.data.original_content = doc.data.original_content;
    auto before = std::move(doc.data);
    doc.data = std::move(update.data);
    try {
        doc.commit_raster_selection(std::move(before), doc.region_selection, std::move(update.selection), label);
    } catch (...) {
        doc.data = std::move(before);
        throw;
    }
}
}  // namespace retas::studio
