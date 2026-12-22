#include "transform_art.hpp"
#include "../../document/vector_document_geometry.hpp"
#include "../../tools/vector/drawing_eraser.hpp"
#include "../../vector/edit/vector_graph_edit.hpp"
#include "retas/brush/engine.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/vector_indication.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <numeric>
#include <set>
#include <stdexcept>

namespace retas::studio {
namespace {
using Point = ContinuousViewPoint;
using Curve = std::array<Point, 3>;
using vector_graph_detail::OwnerLists;
void poll(const std::stop_token& stop) {
    if (stop.stop_requested())
        throw std::runtime_error("transform.cancelled");
}
int ordinate(double value) {
    auto n = std::round(value);
    if (!std::isfinite(n) || n < INT_MIN || n > INT_MAX)
        throw std::invalid_argument("transform.invalid");
    return int(n);
}
Point mix(Point a, Point b, double t = .5) {
    return {std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t)};
}
Point point(const Curve& c, double t = .5) {
    return mix(mix(c[0], c[1], t), mix(c[1], c[2], t), t);
}
Curve shape(const VectorLineSpan& s) {
    Point a{s.start.x, s.start.y}, z{s.end.x, s.end.y};
    return {a, s.linear ? mix(a, z) : Point{s.control.x, s.control.y}, z};
}
struct Section {
    double first, last;
    Point control, end;
};
// The perspective image of a polynomial quadratic is rational. Bound the
// error of the midpoint interpolant by the Bernstein hull of N - W * Q.
// Subdivide until the deviation fits half a native (1/16 pixel) grid unit,
// the same quantization already required when storing a DGA control point.
bool representable(const Homography& h, const Curve& source, const Curve& candidate) {
    constexpr int two[]{1, 2, 1}, four[]{1, 4, 6, 4, 1};
    double w[3];
    for (int i = 0; i < 3; ++i)
        w[i] = h.weight(source[i]);
    auto min_w = std::min({w[0], w[1], w[2]});
    if (!(min_w > 0))
        return false;
    for (int n = 1; n < 4; ++n) {
        double x = 0, y = 0;
        for (int i = std::max(n - 2, 0); i <= std::min(n, 2); ++i) {
            const auto p = source[i], q = candidate[n - i];
            double factor = double(two[i] * two[n - i]) / four[n];
            x += factor * (h.m[0] * p.x + h.m[1] * p.y + h.m[2] - w[i] * q.x);
            y += factor * (h.m[3] * p.x + h.m[4] * p.y + h.m[5] - w[i] * q.y);
        }
        if (std::max(std::abs(x), std::abs(y)) > min_w * .5)
            return false;
    }
    return true;
}
void project_curve(std::vector<Section>& pieces, const Homography& h, const Curve& c, double a, double b,
                   const std::stop_token& stop) {
    poll(stop);
    auto p = h.map(c[0]), q = h.map(c[2]), mid = point(c);
    auto ink = h.map(mid);
    Point control{2 * ink.x - (p.x + q.x) * .5, 2 * ink.y - (p.y + q.y) * .5};
    if (representable(h, c, {p, control, q})) {
        pieces.push_back({a, b, control, q});
        return;
    }
    auto half = std::midpoint(a, b);
    if (!(a < half && half < b))
        throw std::invalid_argument("transform.invalid");
    project_curve(pieces, h, {c[0], mix(c[0], c[1]), mid}, a, half, stop);
    project_curve(pieces, h, {mid, mix(c[1], c[2]), c[2]}, half, b, stop);
}
template <class T> int append(VectorLineArchive& g, unsigned slot, std::vector<VectorPoolRecord<T>>& pool, T value) {
    if (g.high_water[slot] == INT_MAX)
        throw std::length_error("transform.invalid");
    auto id = ++g.high_water[slot];
    pool.push_back({id, std::move(value), {}});
    return id;
}
// Copy the selected graph into independent pools, not just a second list
// of the original line IDs. Cutting the private source must leave the
// uncut originals (including material strokes) untouched.
std::map<int, int> copy_lines(Layer& layer, const Layer& source, const drawing_edit::Lines& selected,
                              std::stop_token stop) {
    auto target = decode_vector_line_archive(layer);
    const auto graph = decode_vector_line_archive(source);
    std::array<std::map<int, int>, 6> remap;
    auto include = [&](int kind, int id) {
        if (id >= 0)
            remap[kind].try_emplace(id, -1);
    };
    for (int id : selected)
        include(5, id);
    for (const auto& model : graph.models)
        if (selected.contains(model.value.line)) {
            include(3, model.index);
            for (auto k : model.value.subcurves)
                include(2, k);
            for (auto k : model.value.crosspoints)
                include(4, k);
        }
    for (const auto& sc : graph.subcurves)
        if (remap[2].contains(sc.index)) {
            include(0, sc.value.vertex_a);
            include(0, sc.value.vertex_b);
            for (auto k : sc.value.scales)
                include(1, k);
        }
    for (int k = 0; k < 6; ++k) {
        auto& top = target.high_water[k];
        for (auto& [id, new_id] : remap[k]) {
            if (top == INT_MAX)
                throw std::length_error("transform.invalid");
            new_id = ++top;
        }
    }
    auto project = [&](int kind, int& id) {
        if (id >= 0)
            id = remap[kind].at(id);
    };
    auto clone = [&](int kind, const auto& src, auto& dest, auto adjust) {
        for (auto& record : src)
            if (remap[kind].contains(record.index)) {
                poll(stop);
                auto& copy = dest.emplace_back(record);
                project(kind, copy.index);
                adjust(copy.value);
            }
    };
    clone(0, graph.vertices, target.vertices, [&](auto& vertex) {
        std::erase_if(vertex.subcurves, [&](int sc) { return sc >= 0 && !remap[2].contains(sc); });
        for (auto& sc : vertex.subcurves)
            project(2, sc);
    });
    clone(1, graph.scales, target.scales, [](auto&) {});
    clone(2, graph.subcurves, target.subcurves, [&](auto& c) {
        project(0, c.vertex_a);
        project(0, c.vertex_b);
        project(3, c.model);
        for (auto& key : c.scales)
            project(1, key);
    });
    clone(3, graph.models, target.models, [&](auto& model) {
        project(5, model.line);
        for (auto& k : model.subcurves)
            project(2, k);
        for (auto& k : model.crosspoints)
            project(4, k);
    });
    clone(4, graph.crosspoints, target.crosspoints, [](auto&) {});
    clone(5, graph.lines, target.lines, [&](auto& line) {
        for (auto& entry : line.members)
            project(3, entry.model);
    });
    for (std::size_t i = 0; i < layer.planes.size(); ++i) {
        const auto& p = source.planes.at(i);
        if (p.raster || p.opaque || (p.family != 0x21210001 && p.family != 0x21220001))
            continue;
        OwnerLists orig(p, nullptr), out(layer.planes[i], nullptr);
        auto add = [&](int k, auto& items, const auto& input) {
            for (int id : input)
                if (remap[k].contains(id))
                    items.push_back(remap[k].at(id));
        };
        add(0, out.vertices, orig.vertices);
        add(3, out.models, orig.models);
        add(5, out.lines, orig.lines);
        out.publish(layer.planes[i], nullptr);
    }
    layer.specific = encode_vector_line_archive(target);
    std::map<int, int> parents;
    for (auto [old, new_id] : remap[5])
        parents[new_id] = old;
    return parents;
}
// Reuse vertices and width keys on whole curves. At a cut, detach only
// vertices shared by moved and stationary arcs. Untouched planes retain
// their original identifiers and references.
void relocate(Layer& layer, VectorLineArchive& graph, const drawing_edit::LineEntries& index,
              const drawing_edit::Lines& moving, const Homography& transform, const std::stop_token& stop,
              bool scale_width = false, ProjectedStrokes* strokes = nullptr) {
    const auto x = layer.common.x, y = layer.common.y;
    const auto h = Homography::scale(16, 16) * Homography::translate(-double(x), -double(y)) * transform *
                   Homography::translate(x, y) * Homography::scale(1. / 16, 1. / 16);
    std::map<std::size_t, OwnerLists> lists;
    std::map<int, std::pair<const VectorLineSpan*, std::size_t>> spans;
    for (int id : moving) {
        const auto& entry = index.at(id);
        lists.try_emplace(entry.plane, layer.planes.at(entry.plane), nullptr);
        for (const auto& span : entry.stroke.spans)
            spans.emplace(span.subcurve_index, std::pair{&span, entry.plane});
    }
    std::map<int, std::size_t> positions;
    std::map<int, int> detached;
    std::vector<std::pair<int, VectorVertex>> detached_vertices;
    for (std::size_t i = 0; i < graph.vertices.size(); ++i) {
        auto& [id, v, suffix] = graph.vertices[i];
        positions.emplace(id, i);
        std::vector<int> subset;
        for (int ref : v.subcurves)
            if (spans.contains(ref))
                subset.push_back(ref);
        if (subset.empty())
            continue;
        auto q = h.map({double(v.x), double(v.y)});
        if (subset.size() == v.subcurves.size()) {
            v.x = ordinate(q.x);
            v.y = ordinate(q.y);
        } else {
            std::erase_if(v.subcurves, [&](int ref) { return spans.contains(ref); });
            detached_vertices.emplace_back(id, VectorVertex{ordinate(q.x), ordinate(q.y), std::move(subset)});
        }
    }
    for (auto& [id, v] : detached_vertices) {
        std::set<std::size_t> owners;
        for (int ref : v.subcurves)
            owners.insert(spans.at(ref).second);
        const auto fresh = append(graph, 0, graph.vertices, std::move(v));
        detached.emplace(id, fresh);
        positions.emplace(fresh, graph.vertices.size() - 1);
        for (auto owner : owners)
            lists.at(owner).vertices.push_back(fresh);
    }
    std::map<int, std::size_t> widths;
    for (std::size_t i = 0; i < graph.scales.size(); ++i)
        widths[graph.scales[i].index] = i;
    std::set<int> retired;
    std::map<int, std::vector<int>> replacements;
    const auto original_size = graph.subcurves.size();
    for (std::size_t i = 0; i < original_size; ++i) {
        poll(stop);
        const auto id = graph.subcurves[i].index;
        if (!spans.contains(id))
            continue;
        const auto [saved, plane] = spans.at(id);
        auto curve = graph.subcurves[i].value;
        if (detached.contains(curve.vertex_a))
            curve.vertex_a = detached.at(curve.vertex_a);
        if (detached.contains(curve.vertex_b))
            curve.vertex_b = detached.at(curve.vertex_b);
        const auto points = shape(*saved);
        if (saved->linear) {
            const auto q = h.map(points[0]);
            curve.control_x = ordinate(q.x);
            curve.control_y = ordinate(q.y);
            // Perspective changes the parameter of a linearly moving width
            // knot, even though the geometric segment remains straight.
            const auto w0 = h.weight(points[0]), w1 = h.weight(points[2]);
            if (w0 != w1)
                for (auto key : curve.scales) {
                    auto& value = graph.scales.at(widths.at(key)).value.parameter_bits;
                    const double t = std::bit_cast<float>(value);
                    value = std::bit_cast<unsigned>(float(t * w1 / std::lerp(w0, w1, t)));
                }
            graph.subcurves[i].value = std::move(curve);
            continue;
        }
        std::vector<Section> parts;
        project_curve(parts, h, points, 0., 1., stop);
        if (parts.size() == 1) {
            curve.control_x = ordinate(parts.front().control.x);
            curve.control_y = ordinate(parts.front().control.y);
            graph.subcurves[i].value = std::move(curve);
            continue;
        }
        retired.insert(curve.scales.begin(), curve.scales.end());
        auto& ids = replacements[id];
        ids.push_back(id);
        for (std::size_t j = 1; j < parts.size(); ++j)
            ids.push_back(append(graph, 2, graph.subcurves, VectorSubcurve{}));
        const auto start = graph.subcurves.size() - parts.size() + 1;
        int a = curve.vertex_a;
        for (std::size_t j = 0; j < parts.size(); ++j) {
            const auto& part = parts[j];
            auto b = curve.vertex_b;
            if (j + 1 < parts.size()) {
                b = append(graph, 0, graph.vertices,
                           VectorVertex{ordinate(part.end.x), ordinate(part.end.y), {ids[j], ids[j + 1]}});
                lists.at(plane).vertices.push_back(b);
            }
            VectorSubcurve segment{a, b, ordinate(part.control.x), ordinate(part.control.y), curve.model, {}};
            if (!saved->fixed_width) {
                auto section = drawing_edit::slice(*saved, part.first, part.last);
                for (const auto& key : section.width_nodes)
                    segment.scales.push_back(append(graph, 1, graph.scales,
                                                    VectorLineScale{std::bit_cast<unsigned>(float(key.scale)),
                                                                    std::bit_cast<unsigned>(float(key.parameter))}));
            }
            graph.subcurves[j == 0 ? i : start + j - 1].value = std::move(segment);
            a = b;
        }
        auto& end = graph.vertices.at(positions.at(curve.vertex_b)).value.subcurves;
        auto found = std::find(end.rbegin(), end.rend(), id);
        if (found == end.rend())
            throw std::invalid_argument("transform.invalid");
        *found = ids.back();
    }
    if (!retired.empty()) {
        for (const auto& sub : graph.subcurves)
            for (int k : sub.value.scales)
                retired.erase(k);
        std::erase_if(graph.scales, [&](auto& item) { return retired.contains(item.index); });
    }
    std::set<int> active_profiles, stationary_profiles;
    for (auto& item : graph.models) {
        auto& model = item.value;
        const bool moved = moving.contains(model.line);
        for (int cp : model.crosspoints)
            if (cp >= 0)
                (moved ? active_profiles : stationary_profiles).insert(cp);
        if (!moved || replacements.empty())
            continue;
        std::vector<int> parts;
        for (int sc : model.subcurves) {
            auto r = replacements.find(sc);
            if (r == replacements.end())
                parts.push_back(sc);
            else
                parts.insert(parts.end(), r->second.begin(), r->second.end());
        }
        model.subcurves = std::move(parts);
    }
    std::map<int, int> split_profiles;
    const auto profile_count = graph.crosspoints.size();
    for (std::size_t i = 0; i < profile_count; ++i) {
        const auto id = graph.crosspoints[i].index;
        if (!active_profiles.contains(id))
            continue;
        auto profile = graph.crosspoints[i].value;
        for (unsigned n = 4; n < 14; n += 2) {
            auto q =
                h.map({double(std::bit_cast<int>(profile.words[n])), double(std::bit_cast<int>(profile.words[n + 1]))});
            profile.words[n] = std::bit_cast<unsigned>(ordinate(q.x));
            profile.words[n + 1] = std::bit_cast<unsigned>(ordinate(q.y));
        }
        if (stationary_profiles.contains(id))
            split_profiles.emplace(id, append(graph, 4, graph.crosspoints, profile));
        else
            graph.crosspoints[i].value = profile;
    }
    for (auto& m : graph.models)
        if (moving.contains(m.value.line))
            for (auto& cp : m.value.crosspoints)
                if (split_profiles.contains(cp))
                    cp = split_profiles.at(cp);
    for (auto& [which, list] : lists)
        list.publish(layer.planes.at(which), nullptr);
    if (scale_width) {
        const auto& m = transform.m;
        const double factor = std::sqrt(std::abs(m[0] * m[4] - m[1] * m[3]));
        if (!(factor > 0) || !std::isfinite(factor))
            throw std::invalid_argument("transform.invalid");
        for (auto& row : graph.lines)
            if (moving.contains(row.index)) {
                auto& bits = row.value.half_width_bits;
                const float width = float(std::bit_cast<float>(bits) * factor);
                if (!std::isfinite(width) || width <= 0)
                    throw std::invalid_argument("transform.invalid");
                bits = std::bit_cast<unsigned>(width);
            }
    }
    std::vector<int> changed(moving.begin(), moving.end());
    std::uint64_t work{};
    vector_geometry_detail::rebuild_lines(graph, changed, work, stop, true);
    layer.specific = encode_vector_line_archive(graph);
    for (std::size_t n = 0; n < graph.high_water.size(); ++n)
        layer.runtime_vector_high_water[n] =
            std::max(layer.runtime_vector_high_water[n].value_or(-1), graph.high_water[n]);
    // Refuse a malformed projection before publishing the detached edit.
    auto checked = drawing_edit::project_entries(layer, graph);
    if (strokes)
        for (auto& [id, entry] : checked)
            strokes->emplace(id, std::move(entry.stroke));
}
void relocate(Layer& layer, const drawing_edit::Lines& moving, const Homography& transform, std::stop_token stop,
              bool scale_width = false) {
    poll(stop);
    auto graph = decode_vector_line_archive(layer);
    auto index = drawing_edit::project_entries(layer, graph);
    relocate(layer, graph, index, moving, transform, stop, scale_width);
}
}  // namespace
Layer marked_drawing(const BaseInfo& base, Layer layer, std::span<const std::size_t> planes,
                     const RegionSelection& selection, std::stop_token stop) {
    DocumentData snapshot;
    snapshot.base = base;
    snapshot.dga = true;
    snapshot.current_layer = 0;
    layer.common.flags[2] = 1;
    for (std::size_t i = 0; i < layer.planes.size(); ++i)
        layer.planes[i].common.flags[2] = std::ranges::find(planes, i) != planes.end();
    snapshot.layers.push_back(std::move(layer));
    auto result = prepare_vector_indication_refresh(snapshot, true, selection, selection.vector_flags,
                                                    selection_carrier_dpi(selection, base.dpi), stop);
    return std::move(result.data.layers.front());
}

std::set<int> indicated_lines(const Layer& layer) {
    std::set<int> lines;
    if (layer.common.flags[3])
        for (auto& model : decode_vector_line_archive(layer).models)
            if (model.value.line >= 0 && (model.value.flags & 0x10000u))
                lines.insert(model.value.line);
    return lines;
}

Rect split_line_preview(const BaseInfo& base, Layer& selected, Layer& remaining, std::span<const std::size_t> planes,
                        const RegionSelection& area, std::stop_token stop) {
    const auto lines = indicated_lines(marked_drawing(base, selected, planes, area, stop));
    for (auto plane : planes) {
        auto& front = selected.planes.at(plane);
        if (front.raster)
            continue;
        auto& back = remaining.planes.at(plane);
        OwnerLists foreground(front, nullptr), background(back, nullptr);
        std::erase_if(foreground.lines, [&](int id) { return !lines.contains(id); });
        std::erase_if(background.lines, [&](int id) { return lines.contains(id); });
        foreground.publish(front, nullptr);
        background.publish(back, nullptr);
    }
    if (lines.empty())
        return {};
    VectorBounds bounds{};
    for (auto& row : decode_vector_line_archive(selected).lines)
        if (lines.contains(row.index))
            vector_graph_detail::unite(bounds, row.value.archived_bounds);
    const auto& pos = selected.common;
    auto edge = [](int value, int offset, int limit, bool high) {
        const double coordinate = double(value) / 16 + offset;
        return int(std::clamp(high ? std::ceil(coordinate) + 1 : std::floor(coordinate) - 1, 0., double(limit)));
    };
    auto x = edge(bounds.left, pos.x, base.width(), false), y = edge(bounds.top, pos.y, base.height(), false);
    return {x, y, edge(bounds.right, pos.x, base.width(), true) - x,
            edge(bounds.bottom, pos.y, base.height(), true) - y};
}

void transform_objects(DocumentData& data, const std::set<int>& lines, const Homography& transform, bool scale_width) {
    if (lines.empty() || transform == Homography{})
        return;
    auto& layer = data.layers.at(data.current_layer);
    const auto* plane = data.active_plane();
    if (!plane || plane->opaque || plane->raster || !plane->common.flags[1] || plane->common.flags[0] || layer.opaque ||
        layer.common.flags[0] || !layer.common.flags[1] || !layer.appearance.visible() || layer.appearance.lock_alpha)
        throw std::invalid_argument("transform.locked");
    const auto references = vector_line_plane_references(*plane);
    std::set<int> present(references.begin(), references.end());
    if (!std::ranges::includes(present, lines))
        throw std::invalid_argument("transform.stale");
    relocate(layer, lines, transform, {}, scale_width);
    brush::synchronize_vectors(data);
}

// Partitioning depends only on the frozen layer and the selection. The
// interactive preview can prepare this immutable data while the artist drags.
struct LineTransform {
    VectorLineArchive graph;
    drawing_edit::LineEntries index;
    drawing_edit::LinePartition pieces;
    std::vector<Bytes> owners;
};
namespace {
LineTransform prepare_lines(const BaseInfo& base, Layer layer, std::span<const std::size_t> planes,
                            const RegionSelection& area, const std::stop_token& stop) {
    LineTransform result;
    auto& [graph, index, pieces, owners] = result;
    if (!(area.vector_flags & 1u)) {
        pieces.selected = indicated_lines(marked_drawing(base, layer, planes, area, stop));
        if (pieces.selected.empty())
            return result;
    }
    poll(stop);
    graph = decode_vector_line_archive(layer);
    poll(stop);
    index = drawing_edit::project_entries(layer, graph);
    if (!(area.vector_flags & 1u))
        return result;
    drawing_edit::SpanSelection ranges;
    for (auto plane : planes) {
        for (int id : vector_line_plane_references(layer.planes.at(plane))) {
            poll(stop);
            const auto& spans = index.at(id).stroke.spans;
            for (std::size_t n = 0; n < spans.size(); ++n) {
                auto parts = drawing_edit::selected_parts(spans[n], layer, area);
                if (!parts.empty())
                    ranges[id].emplace(n, std::move(parts));
            }
        }
    }
    if (ranges.empty())
        return {};
    pieces = partition(layer, graph, index, ranges);
    poll(stop);
    if (!pieces.parents.empty()) {
        index = drawing_edit::project_entries(layer, graph);
        for (auto& plane : layer.planes)
            owners.push_back(std::move(plane.specific));
    }
    return result;
}
}  // namespace

LinePlans prepare_line_transforms(const BaseInfo& base, std::map<std::size_t, Layer> sources, const ArtTargets& targets,
                                  const RegionSelection& area, std::stop_token stop) {
    LinePlans plans;
    for (auto& [i, layer] : sources) {
        poll(stop);
        std::vector<std::size_t> planes;
        for (auto j : targets.at(i))
            if (!layer.planes.at(j).raster)
                planes.push_back(j);
        auto move = prepare_lines(base, std::move(layer), planes, area, stop);
        plans.emplace(i, std::make_shared<const LineTransform>(std::move(move)));
    }
    return plans;
}

bool transform_lines(DocumentData& data, std::span<const std::size_t> planes, const RegionSelection& selection,
                     const Homography& h, std::stop_token stop, bool duplicate, const LineTransform* prepared,
                     ProjectedStrokes* strokes) {
    auto& layer = data.layers.at(data.current_layer);
    LineTransform local;
    if (!prepared)
        local = prepare_lines(data.base, layer, planes, selection, stop);
    const auto& plan = prepared ? *prepared : local;
    const auto& pieces = plan.pieces;
    if (pieces.selected.empty())
        return false;
    poll(stop);
    std::optional<Layer> detached;
    if (duplicate)
        detached = layer;
    auto& subject = detached ? *detached : layer;
    if (!pieces.parents.empty()) {
        for (std::size_t i = 0; i < subject.planes.size(); ++i)
            if (!subject.planes[i].raster)
                subject.planes[i].specific = plan.owners.at(i);
        // Rebind brush material before moving split centre lines. Ordinary
        // vectors need no serialized intermediate layer.
        if (duplicate || std::ranges::any_of(layer.planes, [](const auto& p) { return p.ink && p.ink->vector; })) {
            subject.specific = encode_vector_line_archive(plan.graph);
            if (!duplicate)
                brush::synchronize_vectors(data, pieces.parents);
        }
    }
    if (duplicate) {
        auto parents = copy_lines(layer, subject, pieces.selected, stop);
        drawing_edit::Lines added;
        for (auto& [id, parent] : parents) {
            added.insert(id);
            if (pieces.parents.contains(parent))
                parent = pieces.parents.at(parent);
        }
        relocate(layer, added, h, stop);
        brush::synchronize_vectors(data, parents);
        return !added.empty();
    }
    auto graph = prepared ? prepared->graph : std::move(local.graph);
    relocate(layer, graph, plan.index, pieces.selected, h, stop, false, strokes);
    brush::synchronize_vectors(data);
    return true;
}
}  // namespace retas::studio
