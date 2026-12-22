#include "liquify_stack.hpp"
#include "liquify_flow.hpp"
#include "vector/liquify.hpp"
#include "warp_stroke.hpp"
#include "../canvas/stroke_projection.hpp"
#include "../studio/project/stroke_surface.hpp"
#include "../studio/drawing_planes.hpp"
#include "retas/operations.hpp"
#include <algorithm>

namespace retas::studio {
struct LiquifyStack::State {
    struct Target {
        std::size_t layer, plane;
        std::unique_ptr<Document> source;
        std::unique_ptr<WarpStroke> stroke;
    };
    DocumentData result;
    std::vector<Target> rasters;
    std::vector<std::unique_ptr<drawing_edit::LiquidLayer>> lines;
    std::shared_ptr<StrokeSurface> surface;
    std::shared_ptr<const PreviewScene> display;
    StrokeOptions opts;
    ToolPoint prior;
    bool changed{};
    State(const Document& d, const StrokeOptions& s, VectorBrushStrokeSample at,
          std::shared_ptr<StrokeSurface> prepared)
        : result(d.data), surface(std::move(prepared)), opts(s), prior{at.client.x, at.client.y, at.pressure} {
        auto& from = d.data;
        if (surface)
            display = surface->base;
        for (std::size_t i = 0; i < from.layers.size(); ++i) {
            const auto& l = from.layers[i];
            const bool current = i == std::size_t(from.current_layer);
            if (opts.targets) {
                if (!opts.targets->contains(i))
                    continue;
            } else if (!current && (opts.process.scope < 2 || (opts.process.scope == 2 && !l.common.flags[2])))
                continue;
            if (l.opaque || !l.appearance.visible() || l.common.flags[0] || !l.common.flags[1] ||
                l.common.resolution != from.base.dpi)
                continue;
            std::set<std::size_t> vectors;
            for (std::size_t j = 0; j < l.planes.size(); ++j) {
                if (opts.targets) {
                    const auto& selection = opts.targets->at(i);
                    if (std::ranges::find(selection, j) == selection.end())
                        continue;
                } else if (!opts.process.scope && j != std::size_t(l.current_plane))
                    continue;
                auto& p = l.planes[j];
                if (p.opaque || p.common.flags[0] || !p.common.flags[1])
                    continue;
                if ((p.raster && p.raster->can_edit() && p.raster->resolution == l.common.resolution) ||
                    (!l.appearance.lock_alpha && line_bitmap_scale(l, p))) {
                    if (display && !StrokeProjection::can_replace(*display, i, j))
                        display.reset();
                    DocumentData copy;
                    copy.base = from.base;
                    copy.current_layer = 0;
                    auto& target = copy.layers.emplace_back();
                    target.family = l.family;
                    target.common = l.common;
                    target.current_plane = 0;
                    target.appearance = l.appearance;
                    target.planes.push_back(p);
                    auto doc = std::make_unique<Document>(std::move(copy));
                    if (!s.process.whole_canvas)
                        doc->region_selection = d.region_selection;
                    auto live = std::make_unique<WarpStroke>(*doc, s, at,
                                                             surface ? surface->sampler : std::weak_ptr<WarpSampler>{});
                    rasters.push_back({i, j, std::move(doc), std::move(live)});
                } else if (!p.raster && !l.appearance.lock_alpha &&
                           (p.family == 0x21210001 || p.family == 0x21220001)) {
                    if (display && !StrokeProjection::supports(*display, i, j))
                        display.reset();
                    vectors.insert(j);
                }
            }
            if (!vectors.empty()) {
                if (!drawing_edit::Index::supported(l))
                    throw std::invalid_argument("studioTools.unsupportedWarp");
                auto index = current && surface ? surface->index.wait() : nullptr;
                lines.push_back(
                    std::make_unique<drawing_edit::LiquidLayer>(d, i, std::move(vectors), std::move(index), s));
            }
        }
        if (lines.empty() && rasters.empty())
            throw std::invalid_argument("studioTools.unsupportedWarp");
        if (!lines.empty())
            move_vectors(prior, true);
    }
    bool move_vectors(ToolPoint end, bool pulse) {
        bool moved = false;
        auto steps =
            deformation_steps(opts.process, prior, end, pulse, {0, 0, result.base.width(), result.base.height()});
        for (auto& s : steps)
            for (auto& target : lines)
                moved |= target->append(s);
        return moved;
    }
    std::vector<Rect> flush(bool release) {
        std::vector<Rect> updates;
        std::shared_ptr<const drawing_edit::Index> next;
        bool vector_changed = false;
        for (auto& layer : lines)
            vector_changed |= layer->flush(result, release, display, updates, next);
        for (auto& item : rasters) {
            auto fresh = item.stroke->flush(release);
            if (fresh.empty())
                continue;
            auto& layer = result.layers[item.layer];
            auto& plane = layer.planes[item.plane];
            plane.raster = item.stroke->data().active_plane()->raster;
            plane.pixels_changed = plane.raster_modified = true;
            plane.ink.reset();
            for (auto b : fresh) {
                b.x += layer.common.x;
                b.y += layer.common.y;
                updates.push_back(b);
            }
            if (display)
                display = std::make_shared<PreviewScene>(
                    StrokeProjection::replace(*display, item.layer, item.plane, *plane.raster));
            changed = true;
        }
        if (surface) {
            if (release)
                surface->revised = std::move(next);
            surface->result = display;
        }
        if (release)
            changed |= vector_changed;
        return updates;
    }
};
LiquifyStack::LiquifyStack(const Document& d, const StrokeOptions& o, VectorBrushStrokeSample p,
                           std::shared_ptr<StrokeSurface> s)
    : state_(std::make_unique<State>(d, o, p, std::move(s))) {
}
LiquifyStack::~LiquifyStack() = default;
bool LiquifyStack::append(VectorBrushStrokeSample p, bool stationary) {
    ToolPoint end{p.client.x, p.client.y, p.pressure};
    auto& s = *state_;
    bool changed = !s.lines.empty() && s.move_vectors(end, stationary);
    for (auto& item : s.rasters)
        changed |= item.stroke->append(p, stationary);
    s.prior = end;
    return changed;
}
std::vector<Rect> LiquifyStack::flush(bool final) {
    return state_->flush(final);
}
const DocumentData& LiquifyStack::data() const {
    return state_->result;
}
bool LiquifyStack::commit(Document& doc) {
    auto& s = *state_;
    if (!s.changed || s.opts.cancellation.stop_requested())
        return false;
    doc.transact(
        "@studioTools.liquify", [&](auto& data) { data = std::move(s.result); }, HistorySelection::PreserveCurrent);
    return true;
}
}  // namespace retas::studio
