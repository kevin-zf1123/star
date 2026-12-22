#include "point_edit.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../brush/path_order.hpp"
#include "../brush/native_graph.hpp"
#include "../brush/vector_ink.hpp"
#include "../../vector/edit/vector_line_smooth.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>

namespace retas::studio {
namespace {
using namespace vector_graph_detail;
P position_of(Editor& e, int id) {
    const auto& v = e.vertex(id);
    return {v.x, v.y};
}
P middle(P a, P b) {
    return {int((std::int64_t(a.x) + b.x) / 2), int((std::int64_t(a.y) + b.y) / 2)};
}
void make_quadratic(Editor& e, int model) {
    auto& m = e.model(model);
    if (!(m.flags & 1))
        return;
    for (int id : m.subcurves) {
        auto& s = e.sub(id);
        auto c = middle(position_of(e, s.vertex_a), position_of(e, s.vertex_b));
        s.control_x = c.x;
        s.control_y = c.y;
    }
    m.flags &= ~1u;
}
int endpoint(Editor& e, VectorLineMember member, bool start) {
    auto& ids = e.model(member.model).subcurves;
    if (ids.empty())
        throw std::invalid_argument("brush.stale");
    return start == bool(member.selector) ? e.sub(ids.front()).vertex_a : e.sub(ids.back()).vertex_b;
}
void split_stroke(Editor& e, int line, int model, int subcurve, float parameter, std::map<int, int>& parents) {
    const auto cut = e.split(model, subcurve, parameter);
    const auto vertex = cut.vertex;
    const auto members = e.line(line).members;
    std::size_t i = 1;
    while (i < members.size() &&
           (endpoint(e, members[i - 1], false) != vertex || endpoint(e, members[i], true) != vertex))
        ++i;
    if (i >= members.size())
        throw std::invalid_argument("pointTool.notSplit");
    if (e.vertex(vertex).subcurves.size() != 2)
        throw std::invalid_argument("pointTool.noNeighbor");
    // Keep the original in its paint slot and put the second half directly
    // behind it. The two endpoints coincide but are independently movable.
    auto found = std::ranges::find(e.owner.lines, line);
    if (found == e.owner.lines.end())
        throw std::invalid_argument("brush.stale");
    int before = std::next(found) == e.owner.lines.end() ? -1 : *std::next(found);
    auto style = e.line(line);
    const int new_id = e.new_line(style, before);
    auto& tail = e.line(new_id).members;
    tail.assign(members.begin() + std::ptrdiff_t(i), members.end());
    e.line(line).members.resize(i);
    for (auto& m : tail)
        e.model(m.model).line = new_id;
    auto& next = e.model(tail.front().model);
    const bool forward = bool(tail.front().selector);
    const int first = forward ? next.subcurves.front() : next.subcurves.back();
    auto pt = position_of(e, vertex);
    auto other = e.create(e.a.vertices, 0, VectorVertex{pt.x, pt.y, {first}});
    e.owner.vertices.push_back(other);
    e.reference(2);
    Editor::remove(e.vertex(vertex).subcurves, first);
    auto& span = e.sub(first);
    (forward ? span.vertex_a : span.vertex_b) = other;
    clear_endpoint(e, members[i - 1].model, !members[i - 1].selector);
    clear_endpoint(e, members[i].model, forward);
    e.cache(new_id, true);
    parents.emplace(new_id, line);
}
void switch_corner(Editor& e, int line, int vertex) {
    auto links = e.vertex(vertex).subcurves;
    if (links.size() != 2 || links[0] == links[1])
        throw std::invalid_argument("pointTool.junction");
    auto p = position_of(e, vertex);
    for (int id : links) {
        auto model = e.sub(id).model;
        if (e.model(model).line != line)
            throw std::invalid_argument("pointTool.noNeighbor");
        make_quadratic(e, model);
    }
    auto adjacent = [&](int id) {
        auto& s = e.sub(id);
        return position_of(e, s.vertex_a == vertex ? s.vertex_b : s.vertex_a);
    };
    auto a = adjacent(links[0]), b = adjacent(links[1]);
    auto m = e.sub(links.front()).model;
    if (m == e.sub(links.back()).model) {
        auto part = e.split(m, links.front(), e.sub(links.front()).vertex_a == vertex ? 0.f : 1.f);
        if (!part.cut)
            throw std::invalid_argument("pointTool.junction");
        for (int id : links) {
            auto q = middle(adjacent(id), p);
            e.sub(id).control_x = q.x;
            e.sub(id).control_y = q.y;
        }
    } else {
        if (!vector_smooth_detail::join_at_vertex(e, line, vertex))
            throw std::invalid_argument("pointTool.junction");
        const double dx = double(b.x) - a.x, dy = double(b.y) - a.y;
        const double length = std::hypot(dx, dy);
        if (!length)
            throw std::invalid_argument("pointTool.junction");
        for (int id : links) {
            const auto q = adjacent(id);
            const auto arm = .5 * std::hypot(double(q.x) - p.x, double(q.y) - p.y);
            const auto scale = (id == links.front() ? -arm : arm) / length;
            e.sub(id).control_x = integer(std::round(p.x + dx * scale));
            e.sub(id).control_y = integer(std::round(p.y + dy * scale));
        }
    }
}
void set_node_width(Editor& e, int line, int vertex, double width) {
    const double base = std::bit_cast<float>(e.line(line).half_width_bits) / 8.;
    if (!(base > 0) || !std::isfinite(base) || !std::isfinite(width) || width < 0 || width > 4096)
        throw std::invalid_argument("brush.target");
    const float scale = float(width / base);
    if (!std::isfinite(scale))
        throw std::invalid_argument("brush.target");
    for (auto member : e.line(line).members) {
        auto& model = e.model(member.model);
        const bool fixed = model.flags & 2;
        model.flags &= ~2u;
        for (auto id : model.subcurves) {
            auto& s = e.sub(id);
            if (fixed)
                for (int marker : s.scales)
                    e.value(e.a.scales, marker).scale_bits = std::bit_cast<unsigned>(1.f);
            if (s.scales.size() <= 1) {
                const unsigned value =
                    s.scales.empty() ? std::bit_cast<unsigned>(1.f) : e.value(e.a.scales, s.scales[0]).scale_bits;
                if (!s.scales.empty()) {
                    e.erase(e.a.scales, 1, s.scales[0]);
                    s.scales.clear();
                }
                for (float t : {0.f, 1.f}) {
                    s.scales.push_back(e.create(e.a.scales, 1, VectorLineScale{value, std::bit_cast<unsigned>(t)}));
                    e.reference();
                }
            }
            if (s.vertex_a == vertex)
                e.value(e.a.scales, s.scales.front()).scale_bits = std::bit_cast<unsigned>(scale);
            if (s.vertex_b == vertex)
                e.value(e.a.scales, s.scales.back()).scale_bits = std::bit_cast<unsigned>(scale);
        }
    }
}
const brush::Stroke* material_of(const Plane& p, int line) {
    if (!p.ink || !p.ink->vector)
        return nullptr;
    for (auto& item : p.ink->strokes)
        if (item && item->path && item->path->geometry.line == line)
            return item.get();
    return nullptr;
}
template <class Keys, class Action>
void at_vertex(const brush::VectorStroke& path, int vertex, Keys& keys, Action action) {
    brush::walk_path(path, [&](std::size_t i, std::size_t raw, bool back) {
        const auto& segment = path.geometry.spans[raw];
        if (segment.vertex_a == vertex)
            action(keys.at(i + back));
        if (segment.vertex_b == vertex)
            action(keys.at(i + !back));
    });
}
void check_target(const Document& doc) {
    const auto& data = doc.data;
    const auto& layer = data.layers.at(data.current_layer);
    const auto& plane = layer.planes.at(layer.current_plane);
    if (!brush::vector_ink::supported(layer, plane) || layer.common.flags[0] || plane.common.flags[0] ||
        !plane.common.flags[1] || !layer.common.flags[1] || !layer.appearance.visible() || layer.appearance.lock_alpha)
        throw std::invalid_argument("brush.target");
}
}  // namespace

double point_opacity(const Plane& plane, int line, int vertex) {
    double alpha = 1;
    if (auto* s = material_of(plane, line))
        at_vertex(*s->path, vertex, s->path->keys, [&](auto& q) { alpha = q.opacity; });
    return alpha;
}

bool change_control(Document& doc, const brush::NativeStroke& source, PointEdit point, std::map<int, int>& parents,
                    StylosInputPlatform platform, std::stop_token stop) {
    check_target(doc);
    const auto old = std::ranges::find(source.spans, point.subcurve, &brush::NativeSpan::subcurve);
    if (old == source.spans.end() || !(point.parameter >= 0 && point.parameter <= 1))
        throw std::invalid_argument("brush.stale");
    doc.transact(
        "@pointTool.move",
        [&](DocumentData& data) {
            auto& layer = data.layers.at(data.current_layer);
            brush::vector_ink::Mutation m(layer);
            auto& e = m.edit;
            e.budget.stop = stop;
            e.platform = platform;
            const auto line = source.line, id = point.subcurve;
            const auto sub = e.sub(id);
            if (sub.model != old->model || e.model(sub.model).line != line || sub.vertex_a != old->vertex_a ||
                sub.vertex_b != old->vertex_b)
                throw std::invalid_argument("brush.stale");
            auto t = float(point.parameter);
            auto vertex = t < .5 ? sub.vertex_a : sub.vertex_b;
            switch (point.operation) {
            case Output::PointAdd: {
                if (t <= 0 || t >= 1)
                    throw std::invalid_argument("pointTool.notSplit");
                make_quadratic(e, sub.model);
                auto pt = vector_probe_detail::node_position(e.resolved_curve(e.model(sub.model), e.sub(id)), t,
                                                             e.budget, platform);
                if (pt == position_of(e, sub.vertex_a) || pt == position_of(e, sub.vertex_b))
                    throw std::invalid_argument("pointTool.notSplit");
                split_subcurve(e, id, t, pt, true);
                break;
            }
            case Output::PointSplit:
                split_stroke(e, line, sub.model, id, t, parents);
                break;
            case Output::PointWidth:
                set_node_width(e, line, vertex, point.value);
                break;
            case Output::PointCorner:
                switch_corner(e, line, vertex);
                break;
            case Output::PointDelete:
                for (int incident : e.vertex(vertex).subcurves) {
                    auto model = e.sub(incident).model;
                    if (e.model(model).line != line)
                        throw std::invalid_argument("pointTool.noNeighbor");
                    make_quadratic(e, model);
                }
                if (!vector_smooth_detail::remove_point(e, line, vertex))
                    throw std::invalid_argument("pointTool.junction");
                break;
            default:
                throw std::invalid_argument("brush.target");
            }
            e.cache(line, true);
            m.publish();
            brush::synchronize_vectors(data, parents);
        },
        HistorySelection::PreserveCurrent);
    return true;
}

bool change_material(Document& doc, const brush::NativeStroke& line, const StrokeOptions& o, Rect& damage) {
    check_target(doc);
    const auto& data = doc.data;
    auto& layer = data.layers.at(data.current_layer);
    auto& plane = *data.active_plane();
    if (line.spans.empty() || (plane.ink && !plane.ink->vector))
        throw std::invalid_argument("brush.target");
    if (o.replace_material && !o.ink_style)
        return false;
    const auto* previous = material_of(plane, line.line);
    auto edit = previous ? std::make_shared<brush::Stroke>(*previous) : std::make_shared<brush::Stroke>();
    auto path = std::make_shared<brush::VectorStroke>();
    if (previous) {
        if (previous->path->geometry != line)
            throw std::invalid_argument("brush.stale");
        *path = *previous->path;
    } else {
        path->geometry = line;
        brush::walk_path(*path, [&](std::size_t i, std::size_t raw, bool back) {
            auto& span = line.spans.at(raw);
            if (!i)
                path->keys.push_back({(back ? span.x1 : span.x0) / 16., (back ? span.y1 : span.y0) / 16.});
            path->keys.push_back({(back ? span.x0 : span.x1) / 16., (back ? span.y0 : span.y1) / 16.});
        });
        edit->samples = path->keys;
        edit->diameter = std::bit_cast<float>(line.half_width_bits) / 8.;
        const auto color = plane.common.color;
        edit->color = {std::uint16_t(color), std::uint16_t(color >> 16), std::uint16_t(color >> 32), 65535};
        auto round = std::make_shared<brush::Style>();
        round->interval = .0625;
        round->spacing = 0;
        round->size = std::clamp(edit->diameter, .1, 2048.);
        edit->style = std::move(round);
        edit->name = "@pointTool.plain";
    }
    edit->fixed_ink = true;
    edit->sampler = brush::Sampler::Material;
    if (o.replace_material) {
        edit->style = o.ink_style;
        edit->name = o.ink_title;
        edit->secondary = {std::uint16_t(o.secondary_color), std::uint16_t(o.secondary_color >> 16),
                           std::uint16_t(o.secondary_color >> 32), std::uint16_t(o.secondary_color >> 48)};
        if (!o.ink_style->limit_reference)
            edit->references.reset();
    } else {
        auto& pt = o.point;
        if (!(pt.value >= 0 && pt.value <= 1) || !(pt.parameter >= 0 && pt.parameter <= 1))
            throw std::invalid_argument("brush.target");
        auto arc = std::ranges::find(line.spans, pt.subcurve, &brush::NativeSpan::subcurve);
        if (arc == line.spans.end())
            throw std::invalid_argument("brush.stale");
        auto id = pt.parameter < .5 ? arc->vertex_a : arc->vertex_b;
        if (point_opacity(plane, line.line, id) == pt.value)
            return false;
        at_vertex(*path, id, path->keys, [&](auto& sample) { sample.opacity = pt.value; });
    }
    edit->path = std::move(path);
    auto ink = plane.ink ? std::make_shared<brush::InkLayer>(*plane.ink) : std::make_shared<brush::InkLayer>();
    if (!plane.ink) {
        ink->owner = layer.common.runtime_identity;
        ink->plane = plane.common.runtime_identity;
        ink->vector = true;
        ink->base = Raster(layer.common.width, layer.common.height, 32, layer.common.resolution);
        ink->rendered = ink->base;
    }
    if (previous) {
        auto it = std::ranges::find_if(ink->strokes, [&](auto& p) { return p.get() == previous; });
        if (it == ink->strokes.end())
            throw std::invalid_argument("brush.stale");
        *it = std::move(edit);
    } else {
        // Retain plane order even when a formerly plain line gains its
        // first material attribute between two existing textured strokes.
        auto refs = vector_line_plane_references(plane);
        auto here = std::ranges::find(refs, line.line);
        if (here == refs.end())
            throw std::invalid_argument("brush.stale");
        std::set<int> behind(std::next(here), refs.end());
        auto put = std::ranges::find_if(
            ink->strokes, [&](auto& item) { return item->path && behind.contains(item->path->geometry.line); });
        ink->strokes.insert(put, std::move(edit));
    }
    if (plane.ink)
        damage = brush::vector_ink::repaint(*ink, *plane.ink);
    else {
        brush::vector_ink::update(*ink);
        damage = ink->footprints.at(0);
    }
    doc.transact(
        o.replace_material ? "@inspection.edit_material" : "@pointTool.opacity",
        [&](DocumentData& d) { d.active_plane()->ink = ink; }, HistorySelection::PreserveCurrent);
    return true;
}
}  // namespace retas::studio
