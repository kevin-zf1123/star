#include "canvas_size.hpp"
#include "../../canvas/overlay_lengths.hpp"
#include "../../document/canvas_bounds.hpp"
#include "../../document/vector_document_geometry.hpp"
#include "retas/brush/engine.hpp"
#include "retas/capacity.hpp"
#include <memory>
#include <utility>
#include <vector>
#include <algorithm>
#include <cmath>

namespace retas::studio {
namespace {
bool busy(const Document& doc) {
    return doc.has_floating_selection() || doc.has_floating_transform() || doc.has_frame_move() ||
           doc.has_vanishing_point_move() || doc.has_text_preview();
}
void check(bool ok) {
    if (!ok)
        throw std::invalid_argument("canvasSize.invalid");
}
int safe(std::int64_t n) {
    check(n >= -capacity::extent && n <= capacity::extent);
    return static_cast<int>(n);
}
void move_ink(Plane& plane, Rect bounds, std::stop_token stop) {
    if (!plane.ink || plane.ink->vector)
        return;
    auto ink = std::make_shared<brush::InkLayer>(*plane.ink);
    ink->base = canvas_detail::reframe(ink->base, bounds, stop);
    ink->rendered = canvas_detail::reframe(ink->rendered, bounds, stop);
    const auto dx = -bounds.x, dy = -bounds.y;
    if (dx || dy) {
        for (auto& entry : ink->strokes) {
            auto line = std::make_shared<brush::Stroke>(*entry);
            for (auto& point : line->samples) {
                point.x += dx;
                point.y += dy;
            }
            if (line->clip.width && line->clip.height) {
                line->clip.x += dx;
                line->clip.y += dy;
            }
            entry = std::move(line);
        }
        for (auto& rect : ink->footprints) {
            rect.x += dx;
            rect.y += dy;
        }
    }
    plane.ink = std::move(ink);
}
void reframe(DocumentData& data, Rect bounds, std::stop_token stop) {
    if (data.encoded_reference)
        data = data.materialize_reference(stop);
    if (data.unrestored_external_content)
        throw std::invalid_argument("canvasSize.unsupported");
    auto& base = data.base;
    const auto dpi = base.dpi;
    std::uint64_t storage{}, work{};
    auto move_mask = [&](auto& owner) {
        if (auto& mask = owner.mask)
            mask = std::make_shared<const Raster>(canvas_detail::reframe(*mask, bounds, stop));
    };
    for (auto& group : data.groups) {
        move_mask(group);
        for (auto& node : group.effects.nodes)
            move_mask(node);
    }
    for (auto& l : data.layers) {
        for (auto& node : l.appearance.effects.nodes)
            move_mask(node);
        if (stop.stop_requested())
            throw std::runtime_error("transform.cancelled");
        if (l.opaque)
            throw std::invalid_argument("canvasSize.unsupported");
        auto& common = l.common;
        const auto x = safe(static_cast<std::int64_t>(common.x) - bounds.x),
                   y = safe(static_cast<std::int64_t>(common.y) - bounds.y);
        const bool vector = vector_geometry_detail::owner(l.family);
        const bool raster = (l.family >> 28) == 1;
        if (!raster && !vector) {
            if (l.family == 0x40001000 || l.family == 0x40000200) {
                common.width = bounds.width;
                common.height = bounds.height;
            } else {
                common.x = x;
                common.y = y;
            }
            continue;
        }
        // Preserve film outside a reduced page. Extending the page again
        // brings the hidden strokes back without scaling or resampling them.
        const auto left = std::min(0, x), top = std::min(0, y);
        const int dx = x - left, dy = y - top;
        const int w = safe(std::max<std::int64_t>(bounds.width, static_cast<std::int64_t>(x) + common.width) - left);
        const int h = safe(std::max<std::int64_t>(bounds.height, static_cast<std::int64_t>(y) + common.height) - top);
        check(w > 0 && h > 0 && common.resolution > 0 && std::isfinite(common.resolution));
        if (vector && (dx || dy)) {
            vector_geometry_detail::translate_cache(l, dx * 16, dy * 16, storage, work, stop);
            l.runtime_vector_cache_extent = {};
        }
        auto material = l.image_material() ? l.appearance.material : nullptr;
        for (auto& p : l.planes) {
            if (p.opaque)
                throw std::invalid_argument("canvasSize.unsupported");
            if (!p.raster)
                continue;
            const auto ratio = p.common.resolution / common.resolution;
            check(ratio > 0 && std::isfinite(ratio) && std::max(w, h) * ratio <= capacity::extent);
            const Rect grid{-static_cast<int>(std::round(dx * ratio)), -static_cast<int>(std::round(dy * ratio)),
                            static_cast<int>(std::round(w * ratio)), static_cast<int>(std::round(h * ratio))};
            check(grid.width > 0 && grid.height > 0);
            if (grid.x || grid.y || p.raster->width != grid.width || p.raster->height != grid.height) {
                auto resized = canvas_detail::reframe(*p.raster, grid, stop);
                move_ink(p, grid, stop);
                p.raster = std::move(resized);
                p.common.width = grid.width;
                p.common.height = grid.height;
                p.pixels_changed = p.raster_modified = true;
            }
        }
        if (auto& mask = l.appearance.mask)
            mask = std::make_shared<const Raster>(canvas_detail::reframe(*mask, {-dx, -dy, w, h}, stop));
        if (material) {
            auto copy = std::make_shared<ImageMaterial>(*material);
            copy->rendered = *l.planes.front().raster;
            copy->from_unit = (Homography::translate(dx, dy) * Homography{copy->from_unit}).m;
            l.appearance.material = std::move(copy);
        }
        common.x = left;
        common.y = top;
        common.width = w;
        common.height = h;
    }
    brush::synchronize_vectors(data);
    base.lengths[0] = {static_cast<double>(bounds.width), 0, dpi};
    base.lengths[1] = {static_cast<double>(bounds.height), 0, dpi};
    if (!base.frame_mode) {
        base.lengths[4] = base.lengths[0];
        base.lengths[5] = base.lengths[1];
        base.lengths[2] = {static_cast<double>(bounds.width / 2), 0, dpi};
        base.lengths[3] = {static_cast<double>(bounds.height / 2), 0, dpi};
    } else {
        base.lengths[2] = {static_cast<double>(overlay_detail::pixels(base.lengths[2], dpi)) - bounds.x, 0, dpi};
        base.lengths[3] = {static_cast<double>(overlay_detail::pixels(base.lengths[3], dpi)) - bounds.y, 0, dpi};
    }
    data.preview.clear();
}
}  // namespace
CanvasChange::CanvasChange(const Project& p, Rect bounds, int anchor, bool all, std::optional<AnimationPaper> paper,
                           bool update_frames)
    : frames_(std::move(paper)), update_frames_(update_frames && frames_ != p.animation_paper()) {
    check(p.editable() && bounds.width > 0 && bounds.height > 0 && bounds.width <= 20000 && bounds.height <= 20000 &&
          static_cast<std::int64_t>(bounds.width) * bounds.height <= capacity::pixels && anchor >= 0 && anchor < 9 &&
          (!frames_ || frames_->valid()));
    const auto& original = p.active().document->data.base;
    for (const auto& d : p.drawings()) {
        if ((!all && d.id != p.active_id()) || d.reference_only || d.pinned)
            continue;
        const auto& doc = *d.document;
        const auto& b = doc.data.base;
        auto rect = bounds;
        const auto left = [&](int w) { return (w - bounds.width) * (anchor % 3) / 2; };
        const auto top = [&](int h) { return (h - bounds.height) * (anchor / 3) / 2; };
        rect.x = safe(static_cast<std::int64_t>(bounds.x) + left(b.width()) - left(original.width()));
        rect.y = safe(static_cast<std::int64_t>(bounds.y) + top(b.height()) - top(original.height()));
        if (rect.x == 0 && rect.y == 0 && rect.width == b.width() && rect.height == b.height())
            continue;
        if (busy(doc))
            throw std::invalid_argument("session.finish_tool");
        items_.push_back({p.key(d.id), d.document, doc.history_revision(), doc.region_selection_generation(), rect,
                          doc.data, doc.grid, doc.guide});
    }
}
void CanvasChange::prepare(std::stop_token stop) {
    for (auto& item : items_) {
        reframe(item.input, item.area, stop);
        item.alternate = std::make_unique<Document>(std::move(item.input));
        item.alternate->grid = std::move(item.grid);
        item.alternate->guide = std::move(item.guide);
        if (item.area.x || item.area.y) {
            move_grid(item.alternate->grid, -item.area.x, -item.area.y);
            move_guide(item.alternate->guide, -item.area.x, -item.area.y);
        }
    }
}
void CanvasChange::exchange(Project& p) {
    for (auto& item : items_) {
        const auto& doc = p.drawing(item.source.id).document;
        if (!item.alternate || doc != item.owner.lock() || busy(*doc) || doc->history_revision() != item.position ||
            (!applied_ && (!p.current(item.source) || doc->region_selection_generation() != item.selection)))
            throw std::logic_error("history.unavailable");
    }
    // No live cel changes until every member, including linked drawings on
    // the other timelines, is known to be the same editable history branch.
    if (update_frames_) {
        auto old = p.animation_paper();
        p.animation_paper(frames_);
        frames_ = std::move(old);
    }
    for (auto& item : items_) {
        auto owner = item.owner.lock();
        owner->exchange_canvas(*item.alternate, !applied_);
        item.position = owner->history_revision();
    }
    applied_ = true;
}
std::vector<DrawingId> CanvasChange::drawings() const {
    std::vector<DrawingId> result;
    for (const auto& item : items_)
        result.push_back(item.source.id);
    return result;
}
}  // namespace retas::studio
