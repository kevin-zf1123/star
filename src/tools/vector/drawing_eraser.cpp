#include "drawing_eraser.hpp"
#include "vector_eraser_stroke.hpp"
#include "../../vector/edit/vector_graph_edit.hpp"
#include "../../io/cel/vector_line_projection.hpp"
#include "retas/vector_color_metadata.hpp"
#include <unordered_set>
#include <utility>
#include <algorithm>
#include <bit>
#include <numeric>
#include <cmath>

namespace retas::drawing_edit {
namespace {
bool visible_at(const Layer& layer, const VectorLineSpan& span, double t) {
    const auto& look = layer.appearance;
    if (!look.mask || !look.mask_enabled)
        return true;
    auto component = [&](double a, double c, double z) {
        double v = span.linear ? std::lerp(a, z, t) : std::lerp(std::lerp(a, c, t), std::lerp(c, z, t), t);
        return int(std::clamp(std::floor(v / 16.), double(INT_MIN), double(INT_MAX)));
    };
    return look.coverage(component(span.start.x, span.control.x, span.end.x),
                         component(span.start.y, span.control.y, span.end.y)) != 0;
}
}  // namespace
std::vector<double> CrossingLayers::locate(std::size_t owner, const VectorLineSpan& original) {
    std::vector<double> found;
    const auto& current = source_.layers.at(owner).common;
    for (std::size_t i = 0; i < source_.layers.size(); ++i) {
        const auto& layer = source_.layers[i];
        if (i == owner || layer.opaque || !layer.common.flags[1] || !layer.common.opacity ||
            !layer.appearance.visible() || !Index::supported(layer) || layer.common.resolution <= 0 ||
            current.resolution <= 0)
            continue;
        const auto& peer = layer.common;
        const double k = peer.resolution / current.resolution;
        const double dx = 16. * (double(current.x) - peer.x) * peer.resolution / source_.base.dpi;
        const double dy = 16. * (double(current.y) - peer.y) * peer.resolution / source_.base.dpi;
        auto quant = [](double value) { return int(std::clamp(value, double(INT_MIN), double(INT_MAX))); };
        auto shifted = original;
        auto& b = shifted.bounds;
        b = {quant(std::floor(b.left * k + dx)), quant(std::floor(b.top * k + dy)), quant(std::ceil(b.right * k + dx)),
             quant(std::ceil(b.bottom * k + dy))};
        if (b.right < 0 || b.bottom < 0 || b.left >= 16. * peer.width || b.top >= 16. * peer.height)
            continue;
        for (auto* p : {&shifted.start, &shifted.control, &shifted.end})
            *p = {p->x * k + dx, p->y * k + dy};
        auto& index = trees_[i];
        if (!index)
            index = std::make_unique<Index>(layer);
        for (auto hit : index->query(b)) {
            const auto& line = index->at(hit.line);
            const auto& p = layer.planes.at(line.plane);
            if (!p.common.flags[1] || !p.common.opacity)
                continue;
            for (double t : crossings(shifted, line.stroke.spans.at(hit.span))) {
                if (!visible_at(layer, shifted, t))
                    continue;
                found.push_back(t);
            }
        }
    }
    return found;
}
namespace {
using vector_graph_detail::unite;
using vector_graph_detail::OwnerLists;
struct Pass {
    std::size_t position{};
    double first{}, last{};
};
struct Cut {
    const Entry& line;
    std::vector<std::size_t> order, position;
    Intervals erased;
    std::optional<Intervals> selected;
    std::optional<std::vector<double>> boundaries;
    explicit Cut(const Entry& e) : line(e) {
        auto& spans = line.stroke.spans;
        order.resize(spans.size());
        std::iota(order.begin(), order.end(), 0);
        position.resize(order.size());
        for (std::size_t i = 0; i < spans.size();) {
            auto j = i + 1;
            while (j < spans.size() && spans[j].model_index == spans[i].model_index)
                ++j;
            if (!line.forward[i])
                std::reverse(order.begin() + i, order.begin() + j);
            for (auto k = i; k < j; ++k)
                position[order[k]] = k;
            i = j;
        }
    }
    double param(std::size_t i, double t) const { return position[i] + (line.forward[i] ? t : 1 - t); }
    // Find cuts once in native traversal order. The geometric parameter
    // on a reverse member runs in the opposite direction to its width keys.
    void locate(const Index& idx, const Layer& l, CrossingLayers* otherLayers, std::size_t owner) {
        auto& result = boundaries.emplace();
        const auto& spans = line.stroke.spans;
        for (std::size_t i = 0; i < spans.size(); ++i) {
            const auto& s = spans[i];
            if (otherLayers)
                for (auto t : otherLayers->locate(owner, s)) {
                    const auto v = param(i, t);
                    if (v > 0 && v < spans.size())
                        result.push_back(v);
                }
            for (auto h : idx.query(s.bounds)) {
                const auto& peer = idx.at(h.line);
                const auto& plane = l.planes[peer.plane];
                if (plane.opaque || !plane.common.flags[1] || !plane.common.opacity)
                    continue;
                if (h.line == line.stroke.line_index) {
                    const auto x = position[h.span], y = position[i];
                    if (std::max(x, y) - std::min(x, y) <= 1)
                        continue;
                }
                auto& other = peer.stroke.spans[h.span];
                for (auto t : crossings(s, other)) {
                    if (!visible_at(l, s, t))
                        continue;
                    const auto v = param(i, t);
                    if (v > 0 && v < spans.size())
                        result.push_back(v);
                }
            }
        }
        std::ranges::sort(result);
        result.erase(std::unique(result.begin(), result.end()), result.end());
    }
    bool add_in_selection(Interval hit, int mode, const Index& idx, const Layer& l, CrossingLayers* other,
                          std::size_t owner, const RegionSelection& selection) {
        if (!selected) {
            auto& windows = selected.emplace();
            for (std::size_t i = 0; i < line.stroke.spans.size(); ++i) {
                for (auto part : selected_parts(line.stroke.spans[i], l, selection)) {
                    auto a = param(i, part.first), b = param(i, part.last);
                    windows.push_back({std::min(a, b), std::max(a, b)});
                }
            }
            combine(windows);
        }
        // Each connected selected run has two hard stops, even if a gap
        // inside a lasso is much narrower than the diameter of the eraser.
        bool changed = false;
        for (auto window : *selected) {
            auto a = std::max(window.first, hit.first), b = std::min(window.last, hit.last);
            if (a < b)
                changed |= add({a, b}, mode, idx, l, other, owner, window);
            if (window.first >= hit.last)
                break;
        }
        return changed;
    }
    bool add(Interval r, int mode, const Index& idx, const Layer& l, CrossingLayers* other = nullptr,
             std::size_t owner = 0, std::optional<Interval> window = {}) {
        const double end = double(order.size());
        if (mode == 1)
            r = {0, end};
        if (mode == 2) {
            if (!boundaries)
                locate(idx, l, other, owner);
            const auto& limits = *boundaries;
            // A member with no peer boundary belongs to one interval,
            // from its first point to its last.
            if (limits.empty())
                r = {0, end};
            else {
                auto a = std::upper_bound(limits.begin(), limits.end(), r.first);
                auto b = std::lower_bound(limits.begin(), limits.end(), r.last);
                auto lo = a == limits.begin() ? 0. : *std::prev(a);
                auto hi = b == limits.end() ? end : *b;
                r = {lo, hi};
            }
        }
        if (window) {
            r.first = std::max(r.first, window->first);
            r.last = std::min(r.last, window->last);
            if (r.first >= r.last)
                return false;
        }
        for (auto old : erased)
            if (old.first <= r.first && old.last >= r.last)
                return false;
        erased.push_back(r);
        combine(erased);
        return true;
    }
    void pieces(bool split, auto emit) const {
        double cursor = 0;
        for (auto part : erased) {
            if (part.first > cursor)
                emit(cursor, part.first, false);
            if (split)
                emit(part.first, part.last, true);
            cursor = part.last;
        }
        if (cursor < order.size())
            emit(cursor, double(order.size()), false);
    }
    void each(double a, double b, auto fn) const {
        for (auto k = std::size_t(a); k < order.size() && double(k) < b; ++k) {
            const auto i = order[k];
            const auto l = std::max(0., a - k), r = std::min(1., b - k);
            if (l >= r)
                continue;
            const bool forward = line.forward[i];
            fn(Pass{i, forward ? l : 1 - r, forward ? r : 1 - l});
        }
    }
    VectorLineSpan part(Pass p) const {
        const auto& s = line.stroke.spans[p.position];
        auto span = p.first == 0 && p.last == 1 ? s : slice(s, p.first, p.last);
        for (auto cut : erased) {
            auto a = param(p.position, p.first), b = param(p.position, p.last);
            if (a == cut.first || a == cut.last)
                span.round_start = true;
            if (b == cut.first || b == cut.last)
                span.round_end = true;
        }
        return span;
    }
    VectorSpanProfiles profile(Pass p) const {
        VectorSpanProfiles result;
        if (!line.profiles.empty()) {
            const auto& saved = line.profiles.at(p.position);
            if (!p.first)
                result.start = saved.start;
            if (p.last == 1)
                result.end = saved.end;
        }
        return result;
    }
    VectorBounds bounds() const {
        VectorBounds out{};
        for (auto r : erased)
            each(r.first, r.last, [&](Pass p) { unite(out, line.stroke.spans.at(p.position).bounds); });
        return out;
    }
    void project(PlaneRender& target, VectorBounds box) const {
        pieces(false, [&](double a, double b, bool) {
            VectorLineStroke item;
            item.line_index = line.stroke.line_index;
            item.color = line.stroke.color;
            VectorBounds area{};
            each(a, b, [&](Pass p) {
                const auto& source = line.stroke.spans[p.position];
                if (!intersects(source.bounds, box) && line.profiles.empty())
                    return;
                auto span = part(p);
                if (span.start == span.end)
                    return;
                unite(area, span.bounds);
                unite(target.model_bounds[span.model_index], span.bounds);
                target.line_profiles.push_back(profile(p));
                item.spans.push_back(std::move(span));
            });
            if (item.spans.empty())
                return;
            target.line_bounds.push_back(area);
            target.lines.strokes.push_back(std::move(item));
        });
    }
};
// Retire only the edited LCs and their exclusively owned payloads. Preserve
// every untouched pool record, identity and plane order, including shared
// end vertices. Interior cuts receive fresh identities in the private graph.
struct Builder {
    VectorLineArchive graph;
    std::vector<OwnerLists> lists;
    std::map<int, std::size_t> vertices;
    std::map<int, VectorLine> lines;
    std::map<int, VectorModelCurve> models;
    std::map<int, VectorSubcurve> spans;
    std::map<int, int> parents;
    std::vector<int> added;
    template <class T> int create(std::vector<VectorPoolRecord<T>>& pool, unsigned kind, T value, int preferred = -1) {
        auto& high = graph.high_water[kind];
        if (preferred < 0 && high == INT32_MAX)
            throw std::length_error("DGA identity exhausted");
        int id = preferred < 0 ? ++high : preferred;
        pool.push_back({id, std::move(value), {}});
        return id;
    }
    explicit Builder(Layer& l, const std::map<int, Cut>& cuts, Lines* selected = nullptr,
                     VectorLineArchive* working = nullptr)
        : graph(working ? std::move(*working) : decode_vector_line_archive(l)) {
        for (auto& p : l.planes) {
            if (!p.raster)
                lists.emplace_back(p, nullptr);
            else
                lists.emplace_back(std::vector<int>{}, std::vector<int>{}, std::vector<int>{});
        }
        std::unordered_set<int> scales, profiles;
        for (auto& r : graph.lines)
            if (cuts.contains(r.index))
                lines.emplace(r.index, std::move(r.value));
        for (auto& r : graph.models)
            if (lines.contains(r.value.line)) {
                for (int cp : r.value.crosspoints)
                    if (cp >= 0)
                        profiles.insert(cp);
                models.emplace(r.index, std::move(r.value));
            }
        for (auto& r : graph.subcurves)
            if (models.contains(r.value.model)) {
                for (int scale : r.value.scales)
                    scales.insert(scale);
                spans.emplace(r.index, std::move(r.value));
            }
        for (auto& r : graph.vertices) {
            std::erase_if(r.value.subcurves, [&](int id) { return spans.contains(id); });
            vertices.emplace(r.index, &r - graph.vertices.data());
        }
        std::erase_if(graph.lines, [&](const auto& r) { return lines.contains(r.index); });
        std::erase_if(graph.models, [&](const auto& r) { return models.contains(r.index); });
        std::erase_if(graph.subcurves, [&](const auto& r) { return spans.contains(r.index); });
        std::erase_if(graph.scales, [&](const auto& r) { return scales.contains(r.index); });
        for (auto& m : graph.models)
            for (int cp : m.value.crosspoints)
                profiles.erase(cp);
        for (auto& list : lists) {
            std::erase_if(list.lines, [&](int id) { return lines.contains(id); });
            std::erase_if(list.models, [&](int id) { return models.contains(id); });
        }
        for (const auto& [id, cut] : cuts) {
            bool first = true;
            auto& list = lists.at(cut.line.plane);
            cut.pieces(selected != nullptr, [&](double a, double b, bool inside) {
                int lc = -1, mc = -1, prior = -1, tail = -1;
                cut.each(a, b, [&](Pass p) {
                    const auto part = cut.part(p);
                    if (part.start == part.end)
                        return;
                    const bool forward = cut.line.forward[p.position];
                    auto& source = spans.at(part.subcurve_index);
                    if (lc < 0) {
                        auto line = lines.at(id);
                        line.members.clear();
                        lc = create(graph.lines, 5, std::move(line), first ? id : -1);
                        first = false;
                        parents.emplace(lc, id);
                        if (inside)
                            selected->insert(lc);
                        list.lines.push_back(lc);
                        added.push_back(lc);
                    }
                    if (prior != part.model_index) {
                        auto model = models.at(part.model_index);
                        model.line = lc;
                        model.subcurves.clear();
                        model.crosspoints = {-1, -1};
                        model.flags &= ~0x30u;
                        mc = create(graph.models, 3, std::move(model));
                        list.models.push_back(mc);
                        graph.lines.back().value.members.push_back({mc, forward ? 1 : 0});
                        prior = part.model_index;
                    }
                    const auto& saved = models.at(prior);
                    auto& model = graph.models.back().value;
                    if (!p.first && saved.subcurves.front() == part.subcurve_index) {
                        model.crosspoints[0] = saved.crosspoints[0];
                        model.flags |= saved.flags & 0x10;
                        profiles.erase(saved.crosspoints[0]);
                    }
                    if (p.last == 1 && saved.subcurves.back() == part.subcurve_index) {
                        model.crosspoints[1] = saved.crosspoints[1];
                        model.flags |= saved.flags & 0x20;
                        profiles.erase(saved.crosspoints[1]);
                    }
                    auto make = [&](VectorPoint point, int original, bool start) {
                        if (original >= 0)
                            return original;
                        if (start && tail >= 0)
                            return tail;
                        auto v = create(graph.vertices, 0, VectorVertex{int(point.x), int(point.y), {}});
                        vertices[v] = graph.vertices.size() - 1;
                        list.vertices.push_back(v);
                        return v;
                    };
                    VectorSubcurve curve;
                    curve.vertex_a = make(part.start, p.first == 0 ? source.vertex_a : -1, forward);
                    curve.vertex_b = make(part.end, p.last == 1 ? source.vertex_b : -1, !forward);
                    tail = forward ? curve.vertex_b : curve.vertex_a;
                    curve.control_x = int(part.control.x);
                    curve.control_y = int(part.control.y);
                    curve.model = mc;
                    for (auto key : part.width_nodes)
                        curve.scales.push_back(create(graph.scales, 1,
                                                      VectorLineScale{std::bit_cast<unsigned>(float(key.scale)),
                                                                      std::bit_cast<unsigned>(float(key.parameter))}));
                    auto sc = create(graph.subcurves, 2, curve);
                    if (forward)
                        model.subcurves.push_back(sc);
                    else
                        model.subcurves.insert(model.subcurves.begin(), sc);
                    graph.vertices.at(vertices.at(curve.vertex_a)).value.subcurves.push_back(sc);
                    graph.vertices.at(vertices.at(curve.vertex_b)).value.subcurves.push_back(sc);
                });
            });
        }
        std::erase_if(graph.crosspoints, [&](auto& r) { return profiles.contains(r.index); });
        std::erase_if(graph.vertices, [&](auto& r) {
            if (!r.value.subcurves.empty())
                return false;
            vertices.erase(r.index);
            return true;
        });
        for (std::size_t i = 0; i < lists.size(); ++i) {
            auto& list = lists[i];
            if (l.planes[i].raster)
                continue;
            std::erase_if(list.vertices, [&](int v) { return !vertices.contains(v); });
            list.publish(l.planes[i], nullptr);
        }
        std::uint64_t work{};
        vector_geometry_detail::rebuild_lines(graph, added, work, {}, true);
        if (working)
            *working = std::move(graph);
        else
            l.specific = encode_vector_line_archive(graph);
    }
};
}  // namespace
void remove_lines(Layer& layer, const Index& index, const Lines& ids) {
    if (ids.empty())
        return;
    std::map<int, Cut> cuts;
    for (int id : ids) {
        const auto& entry = index.at(id);
        auto& cut = cuts.try_emplace(id, entry).first->second;
        cut.erased.push_back({0, double(entry.stroke.spans.size())});
    }
    Builder builder(layer, cuts);
}
LinePartition partition(Layer& layer, VectorLineArchive& graph, const LineEntries& index, const SpanSelection& rows) {
    LinePartition result;
    std::map<int, Cut> cuts;
    for (const auto& [line, intervals] : rows) {
        const auto& entry = index.at(line);
        Cut cut(entry);
        for (const auto& [pos, ranges] : intervals) {
            if (pos >= entry.stroke.spans.size())
                throw std::invalid_argument("Invalid selection span");
            for (const auto [from, to] : ranges) {
                if (!(from >= 0 && from < to && to <= 1))
                    throw std::invalid_argument("Invalid selection bounds");
                auto a = cut.param(pos, from), b = cut.param(pos, to);
                cut.erased.push_back({std::min(a, b), std::max(a, b)});
            }
        }
        combine(cut.erased);
        if (cut.erased.empty())
            continue;
        if (cut.erased.size() == 1 && cut.erased.front() == Interval{0, double(cut.order.size())})
            result.selected.insert(line);
        else
            cuts.emplace(line, std::move(cut));
    }
    if (!cuts.empty()) {
        Builder builder(layer, cuts, &result.selected, &graph);
        result.parents = std::move(builder.parents);
    }
    return result;
}

bool indexed_selection(const Document& doc) {
    const auto& sel = doc.region_selection;
    // Native object selections and a carrier in a different DPI grid need
    // their original selection renderer.
    return !sel.active() || (sel.state != SelectionLayerState::VectorIndicated && !doc.vector_indication_active &&
                             selection_carrier_dpi(sel, doc.data.base.dpi) == doc.data.base.dpi);
}

struct Eraser::Impl {
    const Document& doc;
    const Index& index;
    const Layer& layer;
    EraserSettings settings;
    std::set<std::size_t> targets;
    double radius;
    std::optional<VectorPoint> previous;
    double force{};
    std::map<int, Cut> cuts;
    Lines touched;
    std::map<std::size_t, VectorBounds> dirty;
    std::size_t probes{};
    std::shared_ptr<CrossingLayers> peers;
    std::size_t owner{};
    Impl(const Document& d, const Index& i, const EraserSettings& s, const VectorEraserStrokeView& v,
         std::span<const std::size_t> ids, std::shared_ptr<CrossingLayers> other, std::optional<std::size_t> group)
        : doc(d), index(i), layer(d.data.layers.at(d.data.current_layer)), settings(s), targets(ids.begin(), ids.end()),
          radius(vector_eraser_stroke_detail::eraser_radius(layer, s, v)), peers(std::move(other)),
          owner(group.value_or(d.data.current_layer)) {
        if (s.vector_eraser_type < 0 || s.vector_eraser_type > 2)
            throw std::invalid_argument("Invalid vector eraser mode");
    }
    bool append(VectorEraserStrokeSample p) {
        VectorPoint point{(p.client.x - layer.common.x) * 16, (p.client.y - layer.common.y) * 16};
        if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(p.pressure))
            throw std::invalid_argument("Invalid drawing input");
        const auto r = radius * (settings.pressure_on ? std::clamp(p.pressure, 0., 1.) : 1.);
        Sweep sweep{previous.value_or(point), point, previous ? force : r, r, settings.pattern_raw != 1};
        previous = point;
        force = r;
        bool changed = false;
        for (auto h : index.query(sweep.bounds())) {
            const auto& row = index.at(h.line);
            if (!targets.contains(row.plane))
                continue;
            ++probes;
            if (settings.vector_eraser_type == 1 && !doc.region_selection.active() && cuts.contains(h.line))
                continue;
            const auto& s = row.stroke.spans[h.span];
            for (auto v : covered(s, sweep)) {
                auto& c = cuts.try_emplace(h.line, row).first->second;
                auto a = c.param(h.span, v.first), b = c.param(h.span, v.last);
                const Interval hit{std::min(a, b), std::max(a, b)};
                auto mode = settings.vector_eraser_type;
                const bool updated =
                    doc.region_selection.active()
                        ? c.add_in_selection(hit, mode, index, layer, peers.get(), owner, doc.region_selection)
                        : c.add(hit, mode, index, layer, peers.get(), owner);
                if (updated) {
                    touched.insert(h.line);
                    unite(dirty[row.plane], settings.vector_eraser_type == 0 ? s.bounds : c.bounds());
                    changed = true;
                } else if (c.erased.empty())
                    cuts.erase(h.line);
            }
        }
        return changed;
    }
};
Eraser::Eraser(const Document& d, const Index& i, const EraserSettings& s, const VectorEraserStrokeView& v,
               std::span<const std::size_t> targets, std::shared_ptr<CrossingLayers> other,
               std::optional<std::size_t> owner)
    : state_(std::make_unique<Impl>(d, i, s, v, targets, std::move(other), owner)) {
}
Eraser::~Eraser() = default;
bool Eraser::append(VectorEraserStrokeSample p) {
    return state_->append(p);
}
bool Eraser::changed() const {
    return !state_->cuts.empty();
}
std::size_t Eraser::probes() const {
    return state_->probes;
}
Lines Eraser::take_lines() {
    return std::exchange(state_->touched, {});
}
std::map<std::size_t, VectorBounds> Eraser::damage() const {
    return std::exchange(state_->dirty, {});
}
PlaneRender Eraser::preview(std::size_t plane, VectorBounds box, const std::vector<int>& excluded) const {
    // Blend each remaining interval where its original stroke used to be.
    // Moving all live fragments to the top changes rounding at distant
    // crossings, even when the swept tip never touches those pixels.
    return state_->index.render(plane, box, excluded, [&](auto& target, int id) {
        auto item = state_->cuts.find(id);
        if (item == state_->cuts.end())
            return false;
        item->second.project(target, box);
        return true;
    });
}
Workspace Eraser::finish() const {
    Lines lines;
    for (auto& [id, cut] : state_->cuts)
        lines.insert(id);
    auto subset = state_->index.extract(state_->doc, std::move(lines));
    Builder writer(subset.doc->data.layers.front(), state_->cuts);
    subset.sources = std::move(writer.parents);
    return subset;
}
}  // namespace retas::drawing_edit
