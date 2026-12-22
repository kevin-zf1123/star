#include "vector_ink.hpp"
#include "../vector/stylos_append.hpp"
#include "../vector/endpoint_motion.hpp"
#include "path_order.hpp"
#include "native_graph.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <tuple>
#include <unordered_map>

namespace retas::brush {
namespace vector_ink {
bool supported(const Layer& l, const Plane& p) {
    return !l.opaque && !p.opaque && (l.family == 0x22100000 || l.family == 0x24400000) &&
           (p.family == 0x21210001 || p.family == 0x21220001);
}
void insert(DocumentData& data, VectorStroke& path) {
    auto& target = data.layers.at(data.current_layer);
    auto& plane = target.planes.at(target.current_plane);
    auto& line = path.geometry;
    if (!supported(target, plane) || line.spans.empty() || path.keys.size() != line.spans.size() + 1)
        throw std::invalid_argument("brush.target");
    auto shell = ink_detail::isolated_owner(data);
    auto& layer = shell->data.layers.front();
    Mutation edit(layer);
    auto& e = edit.edit;
    auto& g = edit.graph;
    line.color = plane.common.color;
    VectorLine style;
    style.half_width_bits = line.half_width_bits;
    style.color = line.color;
    line.line = e.new_line(style);
    VectorModelCurve model;
    model.line = line.line;
    model.crosspoints = model.targets = {-1, -1};
    const auto mc = e.create(g.models, 3, std::move(model));
    e.owner.models.push_back(mc);
    e.line(line.line).members.push_back({mc, 1});
    auto vertex = [&](int x, int y) {
        const auto v = e.create(g.vertices, 0, VectorVertex{x, y, {}});
        e.owner.vertices.push_back(v);
        return v;
    };
    int last = -1;
    for (auto& s : line.spans) {
        s.selector = 1;
        s.model = mc;
        s.vertex_a = last < 0 ? vertex(s.x0, s.y0) : last;
        s.vertex_b = last = vertex(s.x1, s.y1);
        if (e.vertex(s.vertex_a).x != s.x0 || e.vertex(s.vertex_a).y != s.y0)
            throw std::invalid_argument("brush.target");
        VectorSubcurve span{s.vertex_a, s.vertex_b, s.control_x, s.control_y, mc, {}};
        for (auto& k : s.width) {
            k.id = e.create(g.scales, 1, VectorLineScale{k.scale_bits, k.parameter_bits});
            span.scales.push_back(k.id);
        }
        s.subcurve = e.create(g.subcurves, 2, std::move(span));
        e.model(mc).subcurves.push_back(s.subcurve);
        e.vertex(s.vertex_a).subcurves.push_back(s.subcurve);
        e.vertex(s.vertex_b).subcurves.push_back(s.subcurve);
    }
    e.cache(line.line, true);
    edit.publish();
    // The native append shifts all six typed pools by their previous high
    // water marks. Read those marks once, without decoding earlier strokes.
    Reader r(target.specific);
    auto header = r.section();
    std::array<std::int64_t, 6> base;
    for (auto& n : base)
        n = std::int64_t(header.i32()) + 1;
    if (!ink_detail::append_line(target, layer))
        throw std::invalid_argument("brush.target");
    line.line += base[5];
    for (auto& s : line.spans) {
        s.model += base[3];
        s.subcurve += base[2];
        s.vertex_a += base[0];
        s.vertex_b += base[0];
        for (auto& k : s.width)
            k.id += base[1];
    }
}
void erase(DocumentData& d, int line) {
    Mutation m(d.layers.at(d.current_layer));
    if (std::ranges::find(m.edit.owner.lines, line) == m.edit.owner.lines.end())
        throw std::invalid_argument("brush.stale");
    vector_graph_detail::erase_line(m.edit, line);
    m.publish();
}
bool matches(const Layer& l, std::size_t plane, const InkLayer& ink) {
    if (!ink.vector || !supported(l, l.planes.at(plane)) || l.common.width != ink.base.width ||
        l.common.height != ink.base.height || l.common.resolution != ink.base.resolution)
        return false;
    const auto native = drawing_strokes(l, plane);
    std::unordered_map<int, const NativeStroke*> refs;
    for (auto& stroke : native)
        refs.emplace(stroke.line, &stroke);
    for (auto& line : ink.strokes) {
        if (!line->path)
            return false;
        const auto& geometry = line->path->geometry;
        auto it = refs.find(geometry.line);
        if (it == refs.end() || *it->second != geometry)
            return false;
        refs.erase(it);
    }
    return true;
}
}  // namespace vector_ink
namespace {
// Preserve pressure, tilt and material settings on pieces produced by native
// cuts. Surviving span and vertex IDs link each piece to its parent, even
// when the native eraser allocates a different LC for the right-hand piece.
struct Bindings {
    struct Source {
        const Stroke* line{};
        std::size_t index{}, key{};
        bool backward{};
    };
    std::unordered_map<int, Source> line, span, vertex;
    const std::map<int, std::pair<int, double>>* subdivisions{};
    explicit Bindings(const InkLayer& ink, const std::set<int>* captured = nullptr) {
        for (auto& s : ink.strokes) {
            const auto& geom = s->path->geometry;
            if (captured && !captured->contains(geom.line))
                continue;
            line.emplace(geom.line, Source{s.get(), 0});
            walk_path(*s->path, [&](std::size_t i, std::size_t raw, bool back) {
                auto& seg = geom.spans[raw];
                span.emplace(seg.subcurve, Source{s.get(), raw, i, back});
                vertex.emplace(seg.vertex_a, Source{s.get(), i + back});
                vertex.emplace(seg.vertex_b, Source{s.get(), i + !back});
            });
        }
    }
    const Stroke* find(const NativeStroke& geom) const {
        if (auto it = line.find(geom.line); it != line.end())
            return it->second.line;
        for (auto& seg : geom.spans) {
            if (auto it = span.find(seg.subcurve); it != span.end()) {
                const auto& previous = it->second.line->path->geometry.spans[it->second.index];
                if (previous.vertex_a == seg.vertex_a || previous.vertex_b == seg.vertex_b)
                    return it->second.line;
            }
            for (auto v : {seg.vertex_a, seg.vertex_b})
                if (auto it = vertex.find(v); it != vertex.end())
                    return it->second.line;
        }
        return nullptr;
    }
    Sample at(int id, int x, int y, const Stroke& s) const {
        const auto& path = *s.path;
        Sample out;
        if (auto it = vertex.find(id); it != vertex.end() && it->second.line == &s)
            out = path.keys.at(it->second.index);
        else {
            std::optional<StrokeHit> given;
            if (subdivisions)
                if (auto info = subdivisions->find(id); info != subdivisions->end()) {
                    auto [parent, t] = info->second;
                    if (auto pos = span.find(parent); pos != span.end() && pos->second.line == &s)
                        given = StrokeHit{0, pos->second.index, t};
                }
            const auto hit =
                given ? *given : nearest_span(std::span{&path.geometry, 1}, {double(x), double(y)}).value();
            const auto& from = span.at(path.geometry.spans[hit.span].subcurve);
            const auto& a = path.keys.at(from.key);
            const auto& b = path.keys.at(from.key + 1);
            auto t = from.backward ? 1. - hit.parameter : hit.parameter;
            out = a;
            out.pulses = 0;
            out.velocity = a.velocity < 0 || b.velocity < 0 ? -1. : std::lerp(a.velocity, b.velocity, t);
            out.pressure = std::lerp(a.pressure, b.pressure, t);
            out.tilt_x = std::lerp(a.tilt_x, b.tilt_x, t);
            out.tilt_y = std::lerp(a.tilt_y, b.tilt_y, t);
            out.rotation = a.rotation + t * std::remainder(b.rotation - a.rotation, 360.);
            out.opacity = std::lerp(a.opacity, b.opacity, t);
            out.width = std::lerp(a.width, b.width, t);
            out.time_ns = t < .5 ? a.time_ns : b.time_ns;
        }
        out.x = x / 16.;
        out.y = y / 16.;
        return out;
    }
    // A join keeps one line ID but both inputs still own their surviving
    // subcurves. Trust another stroke only when the subcurve and endpoint
    // identity agree. A newly allocated vertex after a split has no such
    // witness and must be sampled on its explicit parent instead.
    Sample endpoint(const NativeSpan& segment, bool start, const Stroke& fallback, bool joined) const {
        auto id = start ? segment.vertex_a : segment.vertex_b;
        auto x = start ? segment.x0 : segment.x1, y = start ? segment.y0 : segment.y1;
        if (joined) {
            auto old = span.find(segment.subcurve);
            if (old != span.end() && old->second.line != &fallback) {
                auto& s = *old->second.line;
                auto& ref = s.path->geometry.spans[old->second.index];
                if ((id == ref.vertex_a && x == ref.x0 && y == ref.y0) ||
                    (id == ref.vertex_b && x == ref.x1 && y == ref.y1))
                    return at(id, x, y, s);
            }
        }
        return at(id, x, y, fallback);
    }
    // Only changed native line records need control point rebinding.
    // Shared boundary vertices do not imply ownership of an unrelated line.
    struct Match {
        const Stroke* original{};
        std::shared_ptr<const Stroke> replacement;
    };
    Match bind(NativeStroke geometry, const std::map<int, int>& parents) const {
        const auto parent = parents.find(geometry.line);
        const auto* source = parent != parents.end()
                                 ? (line.contains(parent->second) ? line.at(parent->second).line : nullptr)
                                 : find(geometry);
        if (!source || geometry.spans.empty() || std::ranges::any_of(geometry.spans, [](const auto& span) {
                return !span.fixed_width && span.width.empty();
            }))
            return {};
        if (geometry == source->path->geometry)
            return {source, {}};
        auto path = std::make_shared<VectorStroke>();
        path->geometry = std::move(geometry);
        path->keys.reserve(path->geometry.spans.size() + 1);
        walk_path(*path, [&](std::size_t, std::size_t raw, bool back) {
            auto& segment = path->geometry.spans[raw];
            if (path->keys.empty())
                path->keys.push_back(endpoint(segment, !back, *source, parent == parents.end()));
            path->keys.push_back(endpoint(segment, back, *source, parent == parents.end()));
        });
        auto copy = std::make_shared<Stroke>(*source);
        copy->path = std::move(path);
        return {source, std::move(copy)};
    }
};
// A stroke keeps its ink, seed, stencil and source contact. Subdivision
// allocates native vertex and scale IDs on release. These IDs are not
// inputs to the sampler, but every coordinate, width key and axis is.
bool equivalent_deposits(const InkLayer& previous, const InkLayer& next) {
    if (previous.strokes.size() != next.strokes.size())
        return false;
    for (std::size_t i = 0; i < next.strokes.size(); ++i) {
        if (previous.strokes[i] == next.strokes[i])
            continue;
        const auto& a = *previous.strokes[i];
        const auto& b = *next.strokes[i];
        if (!a.path || !b.path || a.path->storage_order != b.path->storage_order || a.style != b.style ||
            a.seed != b.seed || a.diameter != b.diameter || a.color != b.color || a.secondary != b.secondary ||
            a.clip != b.clip || a.stencil != b.stencil || a.sampler != b.sampler || a.fixed_ink != b.fixed_ink ||
            a.keep_alpha != b.keep_alpha || a.references != b.references || a.device != b.device ||
            a.input_zoom != b.input_zoom)
            return false;
        auto axes = [](const Sample& p) {
            return std::tie(p.x, p.y, p.width, p.pressure, p.tilt_x, p.tilt_y, p.rotation, p.velocity, p.time_ns,
                            p.pulses, p.opacity);
        };
        if (!std::ranges::equal(a.path->keys, b.path->keys, {}, axes, axes))
            return false;
        const auto& x = a.path->geometry;
        const auto& y = b.path->geometry;
        if (x.half_width_bits != y.half_width_bits || x.line != y.line || x.color != y.color ||
            x.spans.size() != y.spans.size())
            return false;
        for (std::size_t j = 0; j < x.spans.size(); ++j) {
            auto& u = x.spans[j];
            auto& v = y.spans[j];
            if (u.x0 != v.x0 || u.y0 != v.y0 || u.x1 != v.x1 || u.y1 != v.y1 || u.linear != v.linear ||
                u.fixed_width != v.fixed_width || u.selector != v.selector ||
                (!u.linear && (u.control_x != v.control_x || u.control_y != v.control_y)))
                return false;
            if (!std::ranges::equal(u.width, v.width, [](auto l, auto r) {
                    return l.parameter_bits == r.parameter_bits && l.scale_bits == r.scale_bits;
                }))
                return false;
        }
    }
    return true;
}
}  // namespace
vector_ink::Change vector_ink::reconcile(const std::shared_ptr<const InkLayer>& prior, const Layer& local,
                                         std::size_t plane, const std::set<int>& captured,
                                         const std::map<int, int>& parents,
                                         const std::map<int, std::pair<int, double>>* subdivisions) {
    if (!prior || !prior->vector ||
        std::ranges::none_of(prior->textured_lines, [&](int id) { return captured.contains(id); }))
        return {prior, {}};
    return reconcile_paths(prior, drawing_strokes(local, plane), captured, parents, subdivisions);
}
vector_ink::Change vector_ink::reconcile_paths(const std::shared_ptr<const InkLayer>& prior,
                                               std::vector<NativeStroke> geometry, const std::set<int>& captured,
                                               const std::map<int, int>& parents,
                                               const std::map<int, std::pair<int, double>>* subdivisions,
                                               Replay* cache) {
    Bindings links(*prior, &captured);
    links.subdivisions = subdivisions;
    std::unordered_map<const Stroke*, std::vector<std::shared_ptr<const Stroke>>> edits;
    for (auto& row : geometry) {
        auto hit = links.bind(std::move(row), parents);
        if (hit.original)
            edits[hit.original].push_back(std::move(hit.replacement));
    }
    auto next = std::make_shared<InkLayer>(*prior);
    next->strokes.clear();
    for (auto& old : prior->strokes) {
        // Keep the original paint order. All pieces of a split line occupy
        // their parent's place even if new LC IDs are above unrelated lines.
        if (!captured.contains(old->path->geometry.line))
            next->strokes.push_back(old);
        else if (auto it = edits.find(old.get()); it != edits.end())
            for (auto& piece : it->second)
                next->strokes.push_back(piece ? std::move(piece) : old);
    }
    if (next->strokes == prior->strokes) {
        if (cache)
            cache->last.erase(prior.get());
        return {prior, {}};
    }
    if (cache) {
        auto& last = cache->last[prior.get()];
        if (auto previous = last.lock(); previous && equivalent_deposits(*previous, *next)) {
            // Keep the newly bound native paths. Reuse only the material
            // pixels that the display worker already holds for this contact.
            next->rendered = previous->rendered;
            next->footprints = previous->footprints;
            next->textured_lines = previous->textured_lines;
            last = next;
            return {std::move(next), {}};
        }
        last = next;
    }
    auto dirty = repaint(*next, *prior, cache);
    if (next->strokes.empty())
        next.reset();
    return {std::move(next), dirty};
}
void synchronize_vectors(DocumentData& d, const std::map<int, int>& parents) {
    for (auto& owner : d.layers)
        for (std::size_t i = 0; i < owner.planes.size(); ++i) {
            auto& p = owner.planes[i];
            auto prior = p.ink;
            if (!prior || !prior->vector || vector_ink::matches(owner, i, *prior))
                continue;
            if (!vector_ink::supported(owner, p)) {
                p.ink.reset();
                continue;
            }
            auto ink = std::make_shared<InkLayer>(*prior);
            ink->base = Raster(owner.common.width, owner.common.height, 32, owner.common.resolution);
            ink->strokes.clear();
            Bindings links(*prior);
            std::unordered_map<const Stroke*, std::shared_ptr<const Stroke>> original;
            for (auto& stroke : prior->strokes)
                original.emplace(stroke.get(), stroke);
            for (auto& line : drawing_strokes(owner, i)) {
                auto hit = links.bind(std::move(line), parents);
                if (hit.original)
                    ink->strokes.push_back(hit.replacement ? std::move(hit.replacement) : original.at(hit.original));
            }
            if (ink->strokes.empty())
                p.ink.reset();
            else {
                if (ink->base.width == prior->base.width && ink->base.height == prior->base.height &&
                    ink->base.resolution == prior->base.resolution)
                    vector_ink::repaint(*ink, *prior);
                else
                    vector_ink::update(*ink);
                p.ink = std::move(ink);
            }
        }
}
bool replace_path(Document& doc, int id, const NativeStroke& next, const std::string& label) {
    const auto* p = doc.data.active_plane();
    if (!p || id != next.line || (p->ink && !editable_ink(doc.data)))
        return false;
    const auto& layer = doc.data.layers.at(doc.data.current_layer);
    if (!vector_ink::supported(layer, *p) || p->common.flags[0] || !p->common.flags[1] || layer.common.flags[0] ||
        !layer.common.flags[1])
        return false;
    const NativeStroke* original = nullptr;
    if (p->ink && p->ink->vector) {
        const auto& lines = p->ink->strokes;
        auto at = std::ranges::find_if(lines, [&](auto& s) { return s->path && s->path->geometry.line == id; });
        if (at != lines.end())
            original = &(*at)->path->geometry;
    }
    std::vector<NativeStroke> ordinary;
    if (!original) {
        ordinary = drawing_strokes(layer, layer.current_plane);
        auto it = std::ranges::find(ordinary, id, &NativeStroke::line);
        if (it == ordinary.end())
            return false;
        original = &*it;
    }
    const auto& old = *original;
    if (next == old || old.spans.size() != next.spans.size())
        return false;
    doc.transact(
        label,
        [&](DocumentData& d) {
            vector_ink::Mutation m(d.layers.at(d.current_layer));
            auto& e = m.edit;
            auto finite = [](unsigned n) {
                auto f = std::bit_cast<float>(n);
                return std::isfinite(f) && f >= 0;
            };
            if (!finite(next.half_width_bits) || std::bit_cast<float>(next.half_width_bits) <= 0)
                throw std::invalid_argument("brush.target");
            drawing_edit::EndpointMotion motion;
            std::set<int> old_widths;
            e.line(id).half_width_bits = next.half_width_bits;
            for (std::size_t i = 0; i < old.spans.size(); ++i) {
                const auto& a = old.spans[i];
                const auto& b = next.spans[i];
                const bool new_width = !b.fixed_width && b.width.size() >= 2 &&
                                       std::ranges::all_of(b.width, [](const auto& k) { return k.id == -1; });
                if (a.subcurve != b.subcurve || a.model != b.model || a.vertex_a != b.vertex_a ||
                    a.vertex_b != b.vertex_b ||
                    (!new_width && (a.width.size() != b.width.size() || a.fixed_width != b.fixed_width)))
                    throw std::invalid_argument("brush.stale");
                if (a.linear && !b.linear && (e.model(a.model).flags & 1)) {
                    auto& model = e.model(a.model);
                    model.flags &= ~1u;
                    // A native model can contain several segments. The former
                    // straight siblings need neutral controls when one bends.
                    for (int id : model.subcurves) {
                        auto& seg = e.sub(id);
                        const auto& va = e.vertex(seg.vertex_a);
                        const auto& vb = e.vertex(seg.vertex_b);
                        seg.control_x = int((std::int64_t(va.x) + vb.x) / 2);
                        seg.control_y = int((std::int64_t(va.y) + vb.y) / 2);
                    }
                }
                auto& sub = e.sub(a.subcurve);
                if (!b.linear || (e.model(a.model).flags & 1)) {
                    sub.control_x = b.control_x;
                    sub.control_y = b.control_y;
                }
                if (a.x0 != b.x0 || a.y0 != b.y0)
                    motion.position(a.vertex_a, e.vertex(a.vertex_a), b.x0, b.y0);
                if (a.x1 != b.x1 || a.y1 != b.y1)
                    motion.position(a.vertex_b, e.vertex(a.vertex_b), b.x1, b.y1);
                if (new_width) {
                    old_widths.insert(sub.scales.begin(), sub.scales.end());
                    sub.scales.clear();
                    e.model(a.model).flags &= ~2u;
                    float last = -1;
                    for (auto& key : b.width) {
                        auto t = std::bit_cast<float>(key.parameter_bits);
                        if (!finite(key.scale_bits) || !(t >= 0 && t <= 1 && t > last))
                            throw std::invalid_argument("brush.target");
                        sub.scales.push_back(
                            e.create(m.graph.scales, 1, VectorLineScale{key.scale_bits, key.parameter_bits}));
                        e.reference();
                        last = t;
                    }
                    continue;
                }
                for (std::size_t j = 0; j < a.width.size(); ++j) {
                    if (!finite(b.width[j].scale_bits))
                        throw std::invalid_argument("brush.target");
                    e.value(m.graph.scales, a.width[j].id).scale_bits = b.width[j].scale_bits;
                }
            }
            if (!old_widths.empty()) {
                for (const auto& member : m.graph.subcurves)
                    for (auto k : member.value.scales)
                        old_widths.erase(k);
                for (auto k : old_widths)
                    e.erase(m.graph.scales, 1, k);
            }
            std::set<int> changed{id};
            motion.apply(
                m.graph, [&](int sc) -> const auto& { return e.sub(sc); },
                [&](const auto& profile) {
                    auto fresh = e.create(m.graph.crosspoints, 4, profile.value);
                    vector_graph_detail::record(m.graph.crosspoints, fresh).suffix = profile.suffix;
                    return fresh;
                },
                [&](int owner, int, VectorBounds) { changed.insert(owner); });
            vector_geometry_detail::rebuild_lines(m.graph, {changed.begin(), changed.end()}, m.work, {}, true);
            m.publish();
            synchronize_vectors(d);
        },
        HistorySelection::PreserveCurrent);
    return true;
}
}  // namespace retas::brush
