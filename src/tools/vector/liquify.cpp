#include "liquify.hpp"
#include "curve_writer.hpp"
#include "../brush/vector_ink.hpp"
#include "../../canvas/stroke_projection.hpp"
#include "../../vector/geometry/dga_strokes.hpp"
#include "../../canvas/parallel.hpp"
#include "../../io/cel/vector_line_projection.hpp"
#include "../../vector/edit/vector_graph_edit.hpp"
#include <bit>
#include <algorithm>
#include <numeric>
#include <unordered_map>

namespace retas::drawing_edit {
namespace {
using P = VectorPoint;
using Fits = std::map<int, WarpedCurve>;
using vector_graph_detail::unite;
using Ink = brush::InkLayer;
Rect shifted(Rect box, const CommonElement& l) {
    if (!box.width || !box.height)
        return {};
    return {box.x + l.x, box.y + l.y, box.width, box.height};
}
}  // namespace
struct LiquidLayer::State {
    std::size_t layer;
    std::set<std::size_t> planes;
    std::shared_ptr<const Index> index;
    std::unique_ptr<Document> source;
    brush::vector_ink::Replay replay;
    Fits edits;
    std::map<int, int> owners;
    std::set<int> changed;
    std::set<int> pending;
    std::map<std::size_t, VectorBounds> damage, profile_damage;
    std::stop_token stop;
    bool parallel;
    unsigned resolution;
    State(const Document& original, std::size_t n, std::set<std::size_t> selection, std::shared_ptr<const Index> base,
          const studio::StrokeOptions& opts)
        : layer(n), planes(std::move(selection)), index(std::move(base)), stop(opts.cancellation),
          parallel(opts.process.parallel), resolution(opts.process.detail) {
        replay.parallel = parallel;
        replay.stop = stop;
        DocumentData work;
        work.dga = true;
        work.base = original.data.base;
        work.current_layer = 0;
        work.layers.push_back(original.data.layers.at(layer));
        source = std::make_unique<Document>(std::move(work));
        if (!opts.process.whole_canvas)
            source->region_selection = original.region_selection;
        if (!index)
            index = std::make_shared<Index>(source->data.layers[0]);
    }
    bool append(const studio::Deformation& world) {
        const auto& l = source->data.layers.front().common;
        const auto local = world.local(l.x, l.y, 16);
        auto box = Sweep{local.center, local.center, local.radius, local.radius, false}.bounds();
        std::set<int> nearby;
        for (auto hit : index->query(box)) {
            const auto& row = index->at(hit.line);
            if (!planes.contains(row.plane))
                continue;
            const auto& span = row.stroke.spans.at(hit.span);
            int id = span.subcurve_index;
            if (!edits.contains(id)) {
                WarpedCurve::Inside inside;
                if (source->region_selection.active())
                    inside = [this, x = l.x, y = l.y](P p) {
                        return source->region_selection.contains_document(int(std::floor(p.x / 16)) + x,
                                                                          int(std::floor(p.y / 16)) + y);
                    };
                edits.try_emplace(id, span, std::move(inside));
                owners.emplace(id, hit.line);
            }
            nearby.insert(id);
        }
        // Revisit a previously moved curve even after the pointer has left
        // the original index cell. Baseline bounds alone lose that contact.
        for (auto& [id, curve] : edits)
            if (intersects(curve.bounds(), box))
                nearby.insert(id);
        bool moved = false;
        for (int id : nearby) {
            if (stop.stop_requested())
                throw std::runtime_error("fill.cancelled");
            auto& arc = edits.at(id);
            if (!arc.advance(local))
                continue;
            const auto plane = index->at(owners.at(id)).plane;
            auto& region = damage[plane];
            unite(region, arc.bounds());
            pending.insert(id);
            moved = true;
        }
        return moved;
    }
    // When every moved strand is a textured one, its native line is
    // suppressed by the renderer. Supply the final quadratic shapes to the
    // material engine directly. Native pool IDs are allocated only once,
    // when the stroke is committed.
    bool preview_ink_only(Layer& owner, const Layer& original, const Lines& lines, const PreviewScene& view) {
        std::map<std::size_t, Lines> targets;
        for (auto id : lines) {
            const auto& entry = index->at(id);
            auto& ink = original.planes.at(entry.plane).ink;
            if (!ink || !ink->vector || !StrokeProjection::has_material(view, layer, entry.plane) ||
                std::ranges::find(ink->textured_lines, id) == ink->textured_lines.end())
                return false;
            targets[entry.plane].insert(id);
        }
        int temporary = -1;
        for (auto& [plane, selection] : targets) {
            auto& ink = original.planes.at(plane).ink;
            std::map<int, std::pair<int, double>> samples;
            std::vector<brush::NativeStroke> next;
            for (auto& item : ink->strokes) {
                const auto& path = item->path->geometry;
                if (!selection.contains(path.line))
                    continue;
                auto& stroke = next.emplace_back();
                stroke.line = path.line;
                stroke.color = path.color;
                stroke.half_width_bits = path.half_width_bits;
                std::set<int> curved;
                for (auto& span : path.spans)
                    if (span.linear && changed.contains(span.subcurve))
                        curved.insert(span.model);
                stroke.spans.reserve(path.spans.size());
                for (auto& span : path.spans) {
                    if (!changed.contains(span.subcurve)) {
                        auto& out = stroke.spans.emplace_back(span);
                        if (span.linear && curved.contains(span.model)) {
                            out.linear = false;
                            out.control_x = std::midpoint(span.x0, span.x1);
                            out.control_y = std::midpoint(span.y0, span.y1);
                        }
                        continue;
                    }
                    const auto& fit = edits.at(span.subcurve);
                    int start = span.vertex_a;
                    for (const auto& part : fit.arcs()) {
                        auto& out = stroke.spans.emplace_back(span);
                        out.vertex_a = start;
                        if (&part != &fit.arcs().back()) {
                            if (temporary == INT32_MIN)
                                throw std::length_error("DGA identity exhausted");
                            out.vertex_b = temporary--;
                            samples.emplace(out.vertex_b, std::pair{span.subcurve, part.last});
                        }
                        start = out.vertex_b;
                        out.x0 = int(part.a.x);
                        out.y0 = int(part.a.y);
                        out.x1 = int(part.b.x);
                        out.y1 = int(part.b.y);
                        out.linear = false;
                        out.control_x =
                            part.linear ? int(std::round(std::midpoint(part.a.x, part.b.x))) : int(part.c.x);
                        out.control_y =
                            part.linear ? int(std::round(std::midpoint(part.a.y, part.b.y))) : int(part.c.y);
                        if (fit.arcs().size() > 1 && !out.fixed_width) {
                            out.width.clear();
                            auto subsection = slice(fit.original(), part.first, part.last);
                            for (auto& k : subsection.width_nodes)
                                out.width.push_back({-1, std::bit_cast<unsigned>(float(k.parameter)),
                                                     std::bit_cast<unsigned>(float(k.scale))});
                        }
                    }
                }
            }
            auto revision = brush::vector_ink::reconcile_paths(ink, std::move(next), selection, {}, &samples, &replay);
            owner.planes[plane].ink = std::move(revision.layer);
            if (revision.damage.width)
                unite(damage[plane], grid(revision.damage));
        }
        return true;
    }
    bool flush(DocumentData& dest, bool final, std::shared_ptr<const PreviewScene>& scene, std::vector<Rect>& updates,
               std::shared_ptr<const Index>& committed) {
        if (pending.empty() && !final)
            return false;
        std::vector<WarpedCurve*> work;
        for (auto id : pending)
            work.push_back(&edits.at(id));
        canvas::parallel_tiles(work.size(), parallel, stop, [&](std::size_t i) { work[i]->fit(resolution); });
        for (auto id : pending) {
            if (edits.at(id).changed())
                changed.insert(id);
            else
                changed.erase(id);
        }
        pending.clear();
        const auto& original = source->data.layers[0];
        auto& owner = dest.layers.at(layer);
        Lines lines;
        for (auto id : changed)
            lines.insert(owners.at(id));
        std::shared_ptr<const Index> fresh = index;
        // Clear the last preview's profile extents even on a return to the original stroke.
        for (auto [plane, box] : profile_damage)
            unite(damage[plane], box);
        profile_damage.clear();
        bool only_ink = !lines.empty() && !final && scene && preview_ink_only(owner, original, lines, *scene);
        if (!lines.empty() && !only_ink) {
            auto patch = index->extract(*source, std::move(lines));
            auto& edited = patch.doc->data.layers.front();
            GraphWriter writer(edited);
            writer.write(edited, *index, edits, stop, profile_damage);
            for (auto [plane, box] : profile_damage)
                unite(damage[plane], box);
            CurveUpdate change{writer.graph, writer.sampled, writer.altered};
            Layer updated;
            if (final || !scene) {
                auto previous = dest.current_layer;
                dest.current_layer = int(layer);
                fresh = index->publish(dest, patch, &updated, &change);
                dest.current_layer = previous;
            } else
                fresh = index->stage(patch, edited, &updated, &change);
            for (auto id : fresh->replacement()) {
                const auto& entry = fresh->at(id);
                for (const auto& span : entry.stroke.spans)
                    if (writer.altered.contains(span.subcurve_index))
                        unite(damage[entry.plane], span.bounds);
            }
            if (final && layer == std::size_t(dest.current_layer))
                committed = fresh;
            for (auto plane : planes) {
                auto& ref = original.planes.at(plane);
                if (!ref.ink || !ref.ink->vector)
                    continue;
                if (std::ranges::none_of(ref.ink->textured_lines, [&](auto id) { return patch.captured.contains(id); }))
                    continue;
                auto paths = brush::projected_strokes(updated, plane, writer.graph);
                auto coat = brush::vector_ink::reconcile_paths(ref.ink, std::move(paths), patch.captured,
                                                               fresh->parents(), &writer.sampled, &replay);
                owner.planes[plane].ink = std::move(coat.layer);
                if (coat.damage.width)
                    unite(damage[plane], grid(coat.damage));
            }
        } else if (lines.empty() && !damage.empty()) {
            // Returning to baseline must also remove any previous preview.
            replay.last.clear();
            for (auto plane : planes)
                owner.planes[plane].ink = original.planes[plane].ink;
            if (!scene) {
                owner.specific = original.specific;
                for (auto plane : planes)
                    owner.planes[plane].specific = original.planes[plane].specific;
            }
        }
        for (auto [plane, box] : damage) {
            const auto local = pixels(box, owner.common.width, owner.common.height);
            if (!local.width || !local.height)
                continue;
            updates.push_back(shifted(local, owner.common));
            if (!scene)
                continue;
            auto& p = owner.planes[plane];
            if (!StrokeProjection::supports(*scene, layer, plane)) {
                scene.reset();
                continue;
            }
            static const std::vector<int> none;
            if (!only_ink) {
                auto art = fresh->render(plane, grid(local, 1), p.ink ? p.ink->textured_lines : none);
                std::vector<TileCoord> touched;
                scene =
                    std::make_shared<PreviewScene>(StrokeProjection::redraw(*scene, art, layer, plane, local, touched));
            }
            if (p.ink && StrokeProjection::has_material(*scene, layer, plane))
                scene =
                    std::make_shared<PreviewScene>(StrokeProjection::material(*scene, layer, plane, p.ink->rendered));
        }
        damage.clear();
        return !changed.empty();
    }
};
LiquidLayer::LiquidLayer(const Document& d, std::size_t layer, std::set<std::size_t> planes,
                         std::shared_ptr<const Index> index, const studio::StrokeOptions& o)
    : state_(std::make_unique<State>(d, layer, std::move(planes), std::move(index), o)) {
}
LiquidLayer::~LiquidLayer() = default;
bool LiquidLayer::append(const studio::Deformation& step) {
    return state_->append(step);
}
bool LiquidLayer::flush(DocumentData& dest, bool final, std::shared_ptr<const PreviewScene>& scene,
                        std::vector<Rect>& rectangles, std::shared_ptr<const Index>& fresh) {
    return state_->flush(dest, final, scene, rectangles, fresh);
}
std::size_t LiquidLayer::visited() const {
    return state_->edits.size();
}
}  // namespace retas::drawing_edit
