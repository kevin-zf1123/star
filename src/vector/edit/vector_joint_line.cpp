#include "retas/brush/engine.hpp"
#include "retas/capacity.hpp"
#include "vector_joint_line.hpp"
#include "vector_graph_edit.hpp"
#include "../geometry/vector_curve_query.hpp"
#include "vector_joint_connect.hpp"
#include "vector_joint_fit.hpp"
#include "../../document/vector_draw_history.hpp"
#include "../geometry/vector_temporary_coordinates.hpp"
#include "../../document/modal_document_guard.hpp"
#include "vector_line_smooth.hpp"
#include "retas/vector_color_metadata.hpp"
#include <set>

namespace retas::vector_joint_detail {
namespace {
using namespace vector_graph_detail;
bool vertex_tag(unsigned tag) {
    return tag == 0x21210001 || tag == 0x21220001;
}
bool line_tag(unsigned tag) {
    return vertex_tag(tag) || tag == 0x21110001 || tag == 0x21120001;
}
bool selected(const Plane& p) {
    return p.common.flags[1] && p.common.flags[2] && !p.common.flags[0];
}
bool alive(Editor& edit, int id) {
    return edit.find_value(edit.a.lines, id) != nullptr;
}
int sar(int a, int b) {
    const auto n = std::bit_cast<std::int32_t>(std::uint32_t(a) + std::uint32_t(b));
    return n >= 0 ? n / 2 : -int((-(std::int64_t)n + 1) / 2);
}
P pos(Editor& e, int id) {
    const auto& v = e.vertex(id);
    return {v.x, v.y};
}
struct End {
    int line, model, sub, vertex;
    bool start, physical_start;
    std::size_t plane;
};
End endpoint(Editor& e, int lc, bool start, std::size_t plane) {
    const auto& l = e.line(lc);
    if (l.members.empty())
        throw std::invalid_argument("JointLine requires nonempty LC members");
    const auto member = start ? l.members.front() : l.members.back();
    const auto& m = e.model(member.model);
    if (m.subcurves.empty())
        throw std::invalid_argument("JointLine requires nonempty MC subcurves");
    const bool physical = (member.selector != 0) == start;
    const int sc = physical ? m.subcurves.front() : m.subcurves.back();
    return {lc, member.model, sc, physical ? e.sub(sc).vertex_a : e.sub(sc).vertex_b, start, physical, plane};
}
bool attached(Editor&, const End&);
VectorBounds bounds(const Curve& c) {
    VectorBounds b{std::min(c.start.x, c.end.x), std::min(c.start.y, c.end.y),
                   integer(double(std::max(c.start.x, c.end.x)) + 1),
                   integer(double(std::max(c.start.y, c.end.y)) + 1)};
    if (!c.linear) {
        b.left = std::min(b.left, c.control.x);
        b.top = std::min(b.top, c.control.y);
        b.right = std::max(b.right, integer(double(c.control.x) + 1));
        b.bottom = std::max(b.bottom, integer(double(c.control.y) + 1));
    }
    return b;
}
bool near_box(VectorBounds b, P p, int radius) {
    return std::int64_t(b.left) - radius <= p.x && std::int64_t(b.top) - radius <= p.y &&
           std::int64_t(b.right) + radius > p.x && std::int64_t(b.bottom) + radius > p.y;
}
struct QueryHit {
    int line, model, sub;
    std::size_t plane;
    P point;
    float parameter;
};
Curve live_curve(Editor& e, const VectorModelCurve& model, int sub) {
    const auto& curve = e.sub(sub);
    return {pos(e, curve.vertex_a), {curve.control_x, curve.control_y}, pos(e, curve.vertex_b), bool(model.flags & 1)};
}
std::optional<QueryHit> query(Editor& e, std::size_t current, const Curve* probe, P point, int radius, int excluded) {
    std::optional<QueryHit> result;
    float first = 1;
    int distance = radius * radius;
    const auto roi = probe ? bounds(*probe) : VectorBounds{};
    for (std::size_t p = 0; p < e.layer.planes.size(); ++p) {
        const auto& plane = e.layer.planes[p];
        if (!plane.common.flags[1] || !line_tag(plane.family))
            continue;
        const auto sibling = p == current ? std::vector<int>{} : vector_line_plane_references(plane);
        const auto& lines = p == current ? e.owner.lines : sibling;
        e.budget.charge(sibling.size() + 1);
        for (auto lc : lines) {
            e.budget.charge();
            if (!probe && lc == excluded)
                continue;
            const auto& line = e.line(lc);
            if (probe ? !overlap(line.archived_bounds, roi) : !near_box(line.archived_bounds, point, radius))
                continue;
            for (auto member : line.members) {
                const auto& m = e.model(member.model);
                const auto& raw = m.scalars;
                const VectorBounds saved{raw[0], raw[1], raw[2], raw[3]};
                if (probe ? !overlap(saved, roi) : !near_box(saved, point, radius))
                    continue;
                for (auto sc : m.subcurves) {
                    e.budget.charge(128);
                    if (probe && sc == excluded)
                        continue;
                    const auto c = live_curve(e, m, sc);
                    if (probe ? !overlap(bounds(c), roi) : !near_box(bounds(c), point, radius))
                        continue;
                    if (probe) {
                        for (auto h : vector_query_detail::cross_mode0(c, *probe, e.budget, e.platform))
                            if (h.probe_parameter < first) {
                                first = h.probe_parameter;
                                result = QueryHit{lc, member.model, sc, p, h.point, h.target_parameter};
                            }
                    } else {
                        const auto h = vector_query_detail::nearest(c, point, e.budget, e.platform);
                        const int d = sq(h.point, point);
                        if (d <= distance) {
                            distance = d;
                            result = QueryHit{lc, member.model, sc, p, h.point, h.parameter};
                        }
                    }
                }
            }
        }
    }
    return result;
}
P inward_handle(Editor& e, const End& end, bool tangent) {
    const auto& sub = e.sub(end.sub);
    if (tangent && !(e.model(end.model).flags & 1)) {
        const P handle{sub.control_x, sub.control_y};
        if (handle != pos(e, end.vertex))
            return handle;
    }
    return pos(e, end.physical_start ? sub.vertex_b : sub.vertex_a);
}
std::optional<QueryHit> directed_query(Editor& e, const End& end, const Scope& scope, int length,
                                       bool junction = false) {
    const auto seed = pos(e, end.vertex);
    if (e.vertex(end.vertex).subcurves.size() > 1 || !scope.point(seed, e.budget))
        return {};
    const auto other_end = endpoint(e, end.line, !end.start, end.plane);
    if (seed == pos(e, other_end.vertex))
        return {};
    const auto other = inward_handle(e, end, junction);
    if (other == seed)
        return {};
    const double x = double(std::int64_t(seed.x) - other.x), y = double(std::int64_t(seed.y) - other.y);
    const auto norm = binary64(1 / std::sqrt(binary64(binary64(y * y) + binary64(x * x))));
    const float ux = f32(binary64(norm * x)), uy = f32(binary64(norm * y));
    // The probe excludes its far endpoint and truncates both coordinates.
    // Test the actual radius below, including contacts exactly on the rim.
    const auto reach = junction ? std::min(junction_radius, length) + 2 : length;
    const P extension{integer(double(seed.x) + std::trunc(binary64(double(ux) * reach))),
                      integer(double(seed.y) + std::trunc(binary64(double(uy) * reach)))};
    if (extension != seed) {
        const Curve probe{seed, {}, extension, true};
        if (auto h = query(e, end.plane, &probe, seed, 0, end.sub); h && scope.point(h->point, e.budget))
            return h;
    }
    // A nearest-point fallback can pull a tip backwards across a bar it
    // already crossed. Only a forward intersection can extend a branch.
    if (!junction)
        if (auto h = query(e, end.plane, nullptr, seed, length, end.line); h && scope.point(h->point, e.budget))
            return h;
    return {};
}
bool attached(Editor& e, const End& end) {
    if (e.layer.family & 0x02000000u) {
        auto probe = live_curve(e, e.model(end.model), end.sub);
        if (!end.physical_start)
            std::swap(probe.start, probe.end);
        const auto h = query(e, end.plane, &probe, probe.start, 0, end.sub);
        return h && h->point != probe.end && sq(probe.start, h->point) <= 4096;
    }
    const auto& s = e.sub(end.sub);
    const auto& m = e.model(end.model);
    const int raw = end.start ? s.vertex_a : s.vertex_b;
    if (e.vertex(raw).subcurves.size() > 1)
        return true;
    // 59C060 uses the logical side directly for its first physical Vertex,
    // then the member's bool selector for the opposite MC endpoint.
    const int opposite = end.physical_start ? e.sub(m.subcurves.back()).vertex_b : e.sub(m.subcurves.front()).vertex_a;
    return sq(pos(e, raw), pos(e, opposite)) <= 4096;
}
void activate_width(Editor& e, int lc, float factor, bool multiply) {
    const auto members = e.line(lc).members;
    for (auto v : members) {
        e.model(v.model).flags &= ~2u;
        const auto subs = e.model(v.model).subcurves;
        for (auto sc : subs) {
            const auto scales = e.sub(sc).scales;
            if (scales.empty())
                for (float t : {0.f, 1.f}) {
                    const int id = e.create(
                        e.a.scales, 1,
                        VectorLineScale{std::bit_cast<std::uint32_t>(factor), std::bit_cast<std::uint32_t>(t)});
                    e.sub(sc).scales.push_back(id);
                    e.reference();
                }
            else if (multiply)
                for (auto id : scales) {
                    auto& n = e.value(e.a.scales, id);
                    const auto w = std::bit_cast<float>(n.scale_bits);
                    if (!std::isfinite(w) || w < 0)
                        throw std::invalid_argument("JointLine invalid width scale");
                    n.scale_bits = std::bit_cast<std::uint32_t>(f32(binary64(double(factor) * w)));
                }
        }
    }
}
void match_widths(Editor& e, const End& keep, const End& drop) {
    const float a = std::bit_cast<float>(e.line(keep.line).half_width_bits),
                b = std::bit_cast<float>(e.line(drop.line).half_width_bits);
    if (!std::isfinite(a) || !std::isfinite(b) || a < 0 || b < 0)
        throw std::invalid_argument("JointLine invalid LC width");
    if (a > b) {
        activate_width(e, drop.line, f32(binary64(double(b) / a)), true);
        activate_width(e, keep.line, 1, false);
    } else if (a < b) {
        activate_width(e, keep.line, f32(binary64(double(a) / b)), true);
        activate_width(e, drop.line, 1, false);
        e.line(keep.line).half_width_bits = std::bit_cast<std::uint32_t>(b);
    } else {
        bool variable{};
        for (auto id : {keep.line, drop.line})
            for (auto m : e.line(id).members)
                variable |= !(e.model(m.model).flags & 2);
        if (variable) {
            activate_width(e, keep.line, 1, false);
            activate_width(e, drop.line, 1, false);
        }
    }
}
void merge(Editor& e, const End& keep, const End& drop, const std::map<int, std::size_t>& planes) {
    match_widths(e, keep, drop);
    const auto x = pos(e, keep.vertex), y = pos(e, drop.vertex);
    e.vertex(keep.vertex).x = sar(x.x, y.x);
    e.vertex(keep.vertex).y = sar(x.y, y.y);
    weld(e, keep.vertex, drop.vertex);
    auto members = e.line(drop.line).members;
    if (keep.start == drop.start) {
        std::reverse(members.begin(), members.end());
        for (auto& m : members)
            m.selector = m.selector == 0;
    }
    for (auto m : members)
        e.model(m.model).line = keep.line;
    auto& destination = e.line(keep.line).members;
    destination.insert(keep.start ? destination.begin() : destination.end(), members.begin(), members.end());
    normalize(e, keep.line, planes);
    Editor::remove(e.owner.lines, drop.line);
    e.erase(e.a.lines, 5, drop.line);
}
// A wide correction gesture can contain both ends of several curves.
// Resolve disjoint pairs within a plane before changing any of the owners.
// Vertices at the other end of a joined line may participate in another
// pair. Resolve their current owner from the graph, not from the old line id.
unsigned pair_ends(Editor& e, std::size_t plane, const Scope& scope, int gap, const JointLineSettings& settings,
                   const std::map<int, std::size_t>& owners, VectorBounds& dirty, const ToolHistory* history,
                   double reach) {
    using Ink = const brush::Stroke*;
    std::map<int, Ink> material;
    if (auto ink = e.layer.planes.at(plane).ink; ink && !settings.allow_different) {
        for (const auto& stroke : ink->strokes)
            if (stroke && stroke->path)
                material.emplace(stroke->path->geometry.line, stroke.get());
    }
    auto tip = [&](int id) -> Ink {
        auto it = material.find(id);
        return it == material.end() ? nullptr : it->second;
    };
    auto compatible = [&](int a, int b) {
        if (settings.allow_different)
            return true;
        if (e.line(a).color != e.line(b).color)
            return false;
        auto x = tip(a), y = tip(b);
        if (!x || !y)
            return x == y;
        if (x->color != y->color)
            return false;
        if (x->style == y->style)
            return true;
        if (!x->style || !y->style || x->name != y->name)
            return false;
        const auto& left = *x->style;
        const auto& right = *y->style;
        if (left.hardness != right.hardness || left.thickness != right.thickness || left.angle != right.angle ||
            left.tips.size() != right.tips.size())
            return false;
        for (std::size_t n = 0; n < left.tips.size(); ++n) {
            const auto& l = left.tips[n];
            const auto& r = right.tips[n];
            if (l == r)
                continue;
            if (!l || !r || l->width != r->width || l->height != r->height)
                return false;
            e.budget.charge(l->pixels.size() + l->tones.size() + 1);
            if (l->pixels != r->pixels || l->tones != r->tones)
                return false;
        }
        return true;
    };
    using Cell = std::pair<int, int>;
    auto cell = [&](P p) -> Cell { return {int(std::floor(double(p.x) / gap)), int(std::floor(double(p.y) / gap))}; };
    std::map<Cell, std::vector<std::size_t>> grid;
    struct Candidate {
        End end;
        P point;
    };
    std::vector<Candidate> tips;
    for (int id : e.owner.lines) {
        e.budget.charge();
        if (e.line(id).members.empty())
            continue;
        for (bool start : {true, false}) {
            auto end = endpoint(e, id, start, plane);
            const auto pt = pos(e, end.vertex);
            if (e.vertex(end.vertex).subcurves.size() != 1 || !scope.point(pt, e.budget))
                continue;
            grid[cell(pt)].push_back(tips.size());
            tips.push_back({end, pt});
        }
    }
    // Keep one closest candidate per endpoint to bound memory even when
    // many duplicate strokes share an endpoint. Sort ties in paint order.
    std::vector<std::tuple<std::int64_t, std::size_t, std::size_t>> pairs;
    for (std::size_t i = 0; i < tips.size(); ++i) {
        const auto& a = tips[i];
        const auto [x, y] = cell(a.point);
        auto best = std::int64_t(gap) * gap;
        auto nearest = tips.size();
        for (int v = -1; v <= 1; ++v)
            for (int u = -1; u <= 1; ++u) {
                auto it = grid.find({x + u, y + v});
                if (it == grid.end())
                    continue;
                for (auto j : it->second) {
                    e.budget.charge(4);
                    const auto& b = tips[j];
                    if (i == j || (a.end.line == b.end.line && !settings.correct_join))
                        continue;
                    if (history && !history->moved.empty()) {
                        auto moved = [&](const End& end) { return history->moved.contains({end.line, end.start}); };
                        if (moved(a.end) == moved(b.end))
                            continue;
                    }
                    const auto dx = std::int64_t(a.point.x) - b.point.x, dy = std::int64_t(a.point.y) - b.point.y;
                    if (std::abs(dx) > gap || std::abs(dy) > gap)
                        continue;
                    auto distance = dx * dx + dy * dy;
                    if (distance > best || (distance == best && j >= nearest) || !compatible(a.end.line, b.end.line))
                        continue;
                    best = distance;
                    nearest = j;
                }
            }
        if (nearest != tips.size())
            pairs.emplace_back(best, std::min(i, nearest), std::max(i, nearest));
    }
    std::ranges::sort(pairs);
    std::set<int> consumed;
    auto live = [&](int vertex) -> std::optional<End> {
        if (consumed.contains(vertex))
            return {};
        auto* v = e.find_value(e.a.vertices, vertex);
        if (!v || v->subcurves.size() != 1)
            return {};
        const int id = e.model(e.sub(v->subcurves.front()).model).line;
        if (id < 0 || !alive(e, id) || e.line(id).members.empty())
            return {};
        for (bool start : {true, false}) {
            auto end = endpoint(e, id, start, plane);
            if (end.vertex == vertex)
                return end;
        }
        return {};
    };
    unsigned count{};
    for (auto [distance, i, j] : pairs) {
        auto a = live(tips[i].end.vertex), b = live(tips[j].end.vertex);
        if (!a || !b || (a->line == b->line && !settings.correct_join))
            continue;
        std::optional<JoinFit> fit;
        if (settings.correct_join) {
            fit = fit_tips(e, a->line, a->start, b->line, b->start, reach, settings.endpoint_weight,
                           history ? history->preview : nullptr);
            if (!fit)
                continue;
        }
        consumed.insert(a->vertex);
        consumed.insert(b->vertex);
        unite(dirty, e.line(a->line).archived_bounds);
        unite(dirty, e.line(b->line).archived_bounds);
        if (fit) {
            if (a->line != b->line)
                match_widths(e, *a, *b);
            splice_tips(e, *fit, owners);
        } else
            merge(e, *a, *b, owners);
        if (alive(e, a->line))
            unite(dirty, e.line(a->line).archived_bounds);
        ++count;
    }
    return count;
}
Rect damage(VectorBounds b) {
    const auto floor16 = [](int n) { return n >= 0 ? n / 16 : -int((-(std::int64_t)n + 15) / 16); };
    const auto l = floor16(b.left), t = floor16(b.top);
    const auto r = std::int64_t(floor16(b.right)) + 1, d = std::int64_t(floor16(b.bottom)) + 1;
    return {l, t, integer(r - l), integer(d - t)};
}
}  // namespace
bool eligible_owner(const DocumentData& d, LineEditCaller caller, bool automatic) {
    if (d.current_layer < 0 || d.current_layer >= int(d.layers.size()))
        return false;
    const auto& l = d.layers[std::size_t(d.current_layer)];
    const auto* p = d.active_plane();
    const bool tool = caller == LineEditCaller::Tool;
    return !l.opaque && (l.family == 0x22100000 || l.family == 0x24400000) && l.common.flags[1] &&
           (!tool || !l.common.flags[0]) && p && !p->opaque && !p->raster && line_tag(p->family) &&
           (p->common.opacity_mode != 4 || automatic);
}
bool owner(const DocumentData& d, const JointLineSettings&, LineEditCaller caller) {
    return eligible_owner(d, caller, false);
}
JointLineResult apply(DocumentData& d, const JointLineSettings& s, bool metric, const std::optional<Rect>& bounds,
                      const BinaryMask* mask, const std::optional<Rect>& endpoint_bounds, std::stop_token stop,
                      LineEditCaller caller, const std::optional<RasterSelection>& selection, const Scope* native_scope,
                      std::uint64_t setup_work, PenJoin* pen, std::uint64_t setup_storage, ToolHistory* history) {
    if (!eligible_owner(d, caller, pen != nullptr))
        throw std::invalid_argument("JointLine requires a native Line/TempLine vector owner");
    auto& original = d.layers.at(std::size_t(d.current_layer));
    const auto& c = original.common;
    if ((c.depth != 32 && c.depth != 64) || c.width <= 0 || c.height <= 0 || c.width > retas::capacity::extent ||
        c.height > retas::capacity::extent || !std::isfinite(d.base.dpi) || d.base.dpi <= 0 ||
        !std::isfinite(c.resolution) || c.resolution <= 0)
        throw std::invalid_argument("JointLine requires bounded native16x32/64 vector owner");
    if (mask && (mask->width() != c.width || mask->height() != c.height))
        throw std::invalid_argument("JointLine vector mask dimensions do not match owner");
    if (selection && !selection->has_materialized_mask())
        throw std::invalid_argument("JointLine projected selection has no actual mask carrier");
    const auto platform = history ? history->input_platform : (pen ? pen->input_platform : StylosInputPlatform::Win32);
    const double gap =
        metric ? vector_temporary_detail::raw_millimeters(s.gap_mm, c.resolution, platform) : double(s.gap_px);
    if (!std::isfinite(gap) || gap < 0 || gap > 4096)
        throw std::invalid_argument("JointLine vector gap exceeds bounded native domain");
    JointLineResult result;
    const int raw_gap = pen ? pen->radius16 : integer(std::trunc(binary64(gap * 16)));
    if (!raw_gap)
        return result;
    std::uint64_t storage = pen ? pen->storage : setup_storage, local_work{setup_work};
    auto& work = pen ? pen->work : local_work;
    const bool drawing = (pen || d.dga) && vector_graph_detail::drawing_owner(original);
    const std::uint64_t record_limit = retas::capacity::counter, reference_limit = retas::capacity::counter;
    if (pen && (!native_scope || !native_scope->configured || !vertex_tag(d.active_plane()->family) ||
                pen->radius16 < 0 || pen->radius16 > 440))
        throw std::invalid_argument("Invalid Stylos pen join scope");
    std::uint64_t wire = original.specific.size(), nodes{}, refs{};
    if (original.planes.size() > retas::capacity::count)
        throw std::length_error("JointLine vector plane limit");
    for (const auto& p : original.planes)
        charge(wire, p.specific.size(), retas::capacity::section, "JointLine vector input wire limit");
    if (wire > retas::capacity::section)
        throw std::length_error("JointLine vector input wire limit");
    Budget budget{work, stop};
    budget.charge();
    auto layer = original;
    const bool typed = pen && pen->encoded;
    VectorLineArchive a;
    const VectorLineArchive* verified = nullptr;
    if (typed) {
        // The stroke writer already validated all six pools. Preserve its
        // input archive until the joined candidate has passed validation.
        vector_paint_history_detail::Budget verification{storage, work, stop};
        const auto& source = pen->encoded->verified_graph(original, verification);
        storage = verification.bytes;
        work = verification.work;
        charge(storage, pen->encoded->retained_bytes(), retas::capacity::bytes, "Pen join typed copy exceeds storage");
        budget.charge(wire);
        verified = &source;
        a = source;
    } else {
        charge(storage, wire * 16 + 4096 * 512, retas::capacity::bytes, "JointLine vector storage limit");
        charge(work, drawing ? drawing_parse_work(original, stop) : wire * 8, retas::capacity::counter,
               "JointLine vector parse work limit");
        if (history) {
            history->before.emplace(original);
            charge(storage, history->before->retained_bytes(), retas::capacity::bytes,
                   "JointLine history source storage limit");
            budget.charge(wire);
            a = history->before->graph();
        } else
            a = decode_vector_line_archive(original);
    }
    nodes = a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() + a.crosspoints.size() +
            a.lines.size();
    for (const auto& v : a.vertices)
        refs += v.value.subcurves.size();
    for (const auto& v : a.subcurves)
        refs += v.value.scales.size();
    for (const auto& v : a.models)
        refs += v.value.subcurves.size() + std::ranges::count_if(v.value.crosspoints, [](int id) { return id >= 0; });
    for (const auto& v : a.lines)
        refs += v.value.members.size();
    if (nodes > record_limit || refs > reference_limit)
        throw std::length_error("JointLine vector record/reference limit");
    std::vector<std::size_t> targets;
    std::map<int, std::size_t> planes;
    std::array<std::map<int, bool>, 3> ownership;
    if (drawing) {
        const auto index = [&](auto& ids, const auto& pool) {
            charge(storage, 64ull * pool.size(), retas::capacity::bytes, "Pen join ownership index exceeds storage");
            for (const auto& r : pool) {
                if (ids.empty() || ids.rbegin()->first < r.index) {
                    budget.charge(3);
                    ids.emplace_hint(ids.end(), r.index, false);
                } else {
                    budget.charge(1 + std::bit_width(ids.size()));
                    ids.emplace(r.index, false);
                }
            }
        };
        index(ownership[0], a.vertices);
        index(ownership[1], a.models);
        index(ownership[2], a.lines);
    } else {
        charge(work, 4 * wire, retas::capacity::counter, "JointLine vector ownership validation work limit");
        (void)validated_vector_plane_line_references(original, 0);
    }
    for (std::size_t i = 0; i < layer.planes.size(); ++i) {
        const auto& p = layer.planes[i];
        if (!line_tag(p.family) || p.opaque || p.raster)
            throw std::invalid_argument("JointLine unsupported vector sibling");
        if (p.common.resolution != binary64(c.resolution * 16) || p.common.width || p.common.height || p.common.depth)
            throw std::invalid_argument("JointLine requires native16x sibling DPI");
        const auto topology = vector_line_plane_topology(p);
        charge(refs, topology.vertices.size() + topology.models.size() + topology.lines.size(), reference_limit,
               "JointLine vector plane references limit");
        if (drawing) {
            const std::array lists{&topology.vertices, &topology.models, &topology.lines};
            for (std::size_t lane = 0; lane < lists.size(); ++lane) {
                auto& ids = ownership[lane];
                for (int id : *lists[lane]) {
                    budget.charge(1 + std::bit_width(ids.size()));
                    const auto at = ids.find(id);
                    if (at == ids.end() || at->second)
                        throw std::invalid_argument("Missing or shared pen join plane reference");
                    at->second = true;
                }
            }
        }
        for (auto id : topology.lines)
            if (!planes.emplace(id, i).second)
                throw std::invalid_argument("JointLine competing LC plane owner");
        if (vertex_tag(p.family) &&
            ((pen || (history && !history->moved.empty())) ? int(i) == layer.current_plane : selected(p)))
            targets.push_back(i);
    }
    if (targets.empty())
        return result;
    const Rect roi = endpoint_bounds.value_or(bounds.value_or(Rect{0, 0, c.width, c.height}));
    if (roi.width < 0 || roi.height < 0)
        throw std::invalid_argument("JointLine vector invalid scope rectangle");
    const auto raw = [](std::int64_t n) { return integer(double(n) * 16); };
    Scope scope;
    std::optional<BinaryMask> merged;
    if (native_scope)
        scope = *native_scope;
    else if (selection) {
        // Same adapter contract used by vector width: RasterSelection already
        // projects carrier translation. Consume its immutable contains gate,
        // intersect the optional endpoint mask, then bind the actual bits.
        charge(storage,
               ((std::uint64_t(c.width) + 31) / 32) * c.height * 4 +
                   ((std::uint64_t(c.width) + 255) / 256) * ((std::uint64_t(c.height) + 255) / 256),
               retas::capacity::bytes, "JointLine projected mask storage limit");
        const auto sb = selection->bounds();
        const auto left = std::max<std::int64_t>({0, roi.x, sb.x}), top = std::max<std::int64_t>({0, roi.y, sb.y});
        const auto right = std::min<std::int64_t>(
                       {c.width, std::int64_t(roi.x) + roi.width, std::int64_t(sb.x) + sb.width}),
                   bottom = std::min<std::int64_t>(
                       {c.height, std::int64_t(roi.y) + roi.height, std::int64_t(sb.y) + sb.height});
        if (left < right && top < bottom)
            budget.charge(std::uint64_t(right - left) * std::uint64_t(bottom - top));
        merged.emplace(c.width, c.height);
        for (auto y = top; y < bottom; ++y) {
            budget.charge();
            for (auto x = left; x < right; ++x)
                if (selection->contains(int(x), int(y)) && (!mask || mask->test(int(x), int(y))))
                    merged->set(int(x), int(y));
        }
        scope = Scope::masked(*merged, 16, {0, 0}, roi, budget);
    } else
        scope = mask ? Scope::masked(*mask, 16, {0, 0}, roi, budget)
                     : Scope::rectangle({raw(roi.x), raw(roi.y), raw(std::int64_t(roi.x) + roi.width),
                                         raw(std::int64_t(roi.y) + roi.height)});
    const int list_limit = retas::capacity::count;
    Editor e(a, nullptr, layer, targets.front(), wire, nodes, refs, storage, work, stop, list_limit);
    e.platform = platform;
    e.node_limit = record_limit;
    e.reference_limit = reference_limit;
    e.indexed_lookup = drawing;
    std::size_t current = targets.front();
    const auto use = [&](std::size_t p) {
        if (current == p)
            return;
        e.owner.publish(layer.planes[current], nullptr);
        e.owner = OwnerLists(layer.planes[p], nullptr, list_limit);
        current = p;
    };
    VectorBounds dirty{};
    if (!s.gather_vector_edge && raw_gap > 46340)
        throw std::invalid_argument("JointLine ordinary vector squared gap exceeds signed32 domain");
    int smooth{};
    if (s.smooth_vector_width && !s.correct_join) {
        double distance = double(s.smooth_dist_px) * 16;
        if (metric) {
            // 581000 multiplies by 16/25.4 after the DPI product. Mac 379AB0
            // scales DPI by 16 first and divides the product by 25.4.
            if (caller == LineEditCaller::Tool && platform == StylosInputPlatform::Win32)
                distance = binary64(binary64(s.smooth_dist_mm * c.resolution) * (16. / 25.4));
            else
                distance =
                    vector_temporary_detail::raw_millimeters(s.smooth_dist_mm, binary64(c.resolution * 16), platform);
        }
        if (!std::isfinite(distance) || distance < 0 || distance > 65536)
            throw std::invalid_argument("JointLine vector smoothing distance exceeds bounded domain");
        smooth = platform == StylosInputPlatform::MacI386 ? int(binary64(distance + .5))
                                                          : legacy_rt_double_to_int(distance).value();
    }
    const auto join_end = [&](const End& end, int length, bool interior_only = false) {
        use(end.plane);
        const auto hit = directed_query(e, end, scope, length, interior_only);
        if (!hit)
            return false;
        if (interior_only) {
            // Fit only pairs of tips. For a T junction keep the ordinary
            // directed probe and split, leaving the through line in place.
            // Do not reattach a loop, weld an excluded end pair, or move
            // an end that already meets the target.
            if (hit->line == end.line || pos(e, end.vertex) == hit->point ||
                !vertex_tag(layer.planes[hit->plane].family))
                return false;
            const auto branch = pos(e, end.vertex);
            const auto handle = inward_handle(e, end, true);
            const double dx = double(branch.x) - handle.x, dy = double(branch.y) - handle.y;
            const auto gap_x = double(hit->point.x) - branch.x, gap_y = double(hit->point.y) - branch.y;
            if (dx * gap_x + dy * gap_y <= 0 || std::hypot(gap_x, gap_y) > std::min(length, junction_radius))
                return false;
            const auto bar = live_curve(e, e.model(hit->model), hit->sub);
            double tx = double(bar.end.x) - bar.start.x, ty = double(bar.end.y) - bar.start.y;
            if (!bar.linear) {
                const auto t = double(hit->parameter);
                const auto u = std::lerp(double(bar.control.x) - bar.start.x, double(bar.end.x) - bar.control.x, t);
                const auto v = std::lerp(double(bar.control.y) - bar.start.y, double(bar.end.y) - bar.control.y, t);
                if (u || v) {
                    tx = u;
                    ty = v;
                }
            }
            // Reject grazing hits below 30 degrees, in either stroke order.
            const double cross = dx * ty - dy * tx;
            if ((!tx && !ty) || 4 * cross * cross < (dx * dx + dy * dy) * (tx * tx + ty * ty))
                return false;
            for (bool start : {true, false}) {
                auto target = endpoint(e, hit->line, start, hit->plane);
                auto q = pos(e, target.vertex);
                if (std::hypot(double(q.x) - hit->point.x, double(q.y) - hit->point.y) <= junction_radius)
                    return false;
            }
        }
        if (history) {
            history->planes.insert(end.plane);
            unite(history->display, e.line(end.line).archived_bounds);
        }
        unite(dirty, e.line(end.line).archived_bounds);
        P target = hit->point;
        const auto peer = e.sub(hit->sub);
        const auto snap = pos(e, hit->parameter < .5f ? peer.vertex_a : peer.vertex_b);
        if (sq(target, snap) <= 16)
            target = snap;
        else if (!pen || hit->plane == end.plane) {  // 5B6590 downcasts the peer to VertLine and uses +20 without a
            // null check. A true pure211 interior has no valid native split.
            if (!vertex_tag(layer.planes[hit->plane].family))
                throw std::invalid_argument(
                    "JointLine interior peer split requires its native VertLine topology owner");
            if (history)
                history->planes.insert(hit->plane);
            use(hit->plane);
            unite(dirty, e.line(hit->line).archived_bounds);
            const auto m = e.model(hit->model);
            const bool start = peer.model >= 0 && !m.subcurves.empty() && m.subcurves.front() == hit->sub,
                       last = !m.subcurves.empty() && m.subcurves.back() == hit->sub;
            split_subcurve(e, hit->sub, hit->parameter, target);
            const auto refresh = [&](bool first) {
                vector_edit_detail::retained_endpoint(a, layer, hit->model, first, wire, nodes, refs, storage, work,
                                                      stop, &e);
            };
            if (start)
                refresh(true);
            if (last)
                refresh(false);
            e.slots[4].reset();
            e.cache(hit->line, true);
            unite(dirty, e.line(hit->line).archived_bounds);
        }
        use(end.plane);
        clear_endpoint(e, end.model, end.physical_start);
        e.vertex(end.vertex).x = target.x;
        e.vertex(end.vertex).y = target.y;
        normalize(e, end.line, planes);
        if (alive(e, end.line)) {
            const auto after = e.line(end.line).archived_bounds;
            unite(dirty, after);
            if (history)
                unite(history->display, after);
        }
        return true;
    };
    if ((s.pair_endpoints || s.correct_join) && !pen && caller == LineEditCaller::Tool) {
        double reach = 0;
        if (s.correct_join) {
            reach = 16. * (metric ? s.correction_mm * c.resolution / 25.4 : double(s.correction_px));
            if (!(reach > 0 && reach <= 65536.) || !(s.endpoint_weight >= 1 && s.endpoint_weight <= 32))
                throw std::invalid_argument("Invalid vector join correction settings");
        }
        for (auto p : targets) {
            use(p);
            const auto count = pair_ends(e, p, scope, raw_gap, s, planes, dirty, history, reach);
            if (count && history)
                history->planes.insert(p);
            result.connectors += count;
            result.performed |= count > 0;
        }
        if (history && history->preview)
            return result;
        if (s.correct_join && (!history || history->moved.empty())) {
            for (auto p : targets) {
                use(p);
                const auto ids = e.owner.lines;
                for (int id : ids) {
                    for (bool start : {true, false}) {
                        if (!alive(e, id) || e.line(id).members.empty())
                            break;
                        if (join_end(endpoint(e, id, start, p), raw_gap, true)) {
                            ++result.connectors;
                            result.performed = true;
                        }
                    }
                }
            }
        }
        if (!result.performed)
            return result;
        if (history)
            history->display = dirty;
    } else if (!s.gather_vector_edge) {
        for (auto p : targets) {
            use(p);
            std::map<int, int> next;
            for (std::size_t i = 0; i < e.owner.lines.size(); ++i)
                next[e.owner.lines[i]] = i + 1 < e.owner.lines.size() ? e.owner.lines[i + 1] : -1;
            // Native saved-next fields survive pool release, and reused slots
            // can become live result LCs. Keep links by slot without C++ borrows.
            int id = e.owner.lines.empty() ? -1 : e.owner.lines.front();
            while (id >= 0) {
                budget.charge(128);
                const int following = next.at(id);
                if (alive(e, id) && line_matches(e, e.line(id), scope)) {
                    int result_line = id;
                    VectorBounds joined{};
                    if (connect(e, result_line, p, scope, raw_gap, smooth, planes, next, joined)) {
                        ++result.connectors;
                        result.performed = true;
                        if (s.smooth_line && alive(e, result_line) && !e.line(result_line).members.empty())
                            vector_smooth_detail::smooth(e, result_line, 4, 1, false, scope, planes, joined);
                        unite(dirty, joined);
                        if (history) {
                            history->planes.insert(p);
                            unite(history->display, joined);
                        }
                    }
                }
                id = following;
            }
            const auto ids = e.owner.lines;
            for (int lc : ids) {
                VectorBounds closure{};
                if (!alive(e, lc) || !close_loop(e, lc, scope, raw_gap, planes, closure))
                    continue;
                result.performed = true;
                ++result.connectors;
                if (history) {
                    // 5838BA rebuilds the closed line before querying its only damage box.
                    history->planes.insert(p);
                    if (alive(e, lc)) {
                        const auto after = e.line(lc).archived_bounds;
                        unite(dirty, after);
                        unite(history->display, after);
                    }
                } else
                    unite(dirty, closure);
            }
        }
        // 581340 completes A+B for every target before the all-plane C pass.
        for (auto p : targets) {
            use(p);
            const auto ids = e.owner.lines;
            for (int lc : ids) {
                if (!alive(e, lc) || e.line(lc).members.empty())
                    continue;
                const auto old = e.line(lc).archived_bounds;
                bool changed{};
                if (join_end(endpoint(e, lc, true, p), raw_gap)) {
                    changed = true;
                    ++result.connectors;
                }
                if (alive(e, lc) && !e.line(lc).members.empty() && join_end(endpoint(e, lc, false, p), raw_gap)) {
                    changed = true;
                    ++result.connectors;
                }
                if (changed) {
                    result.performed = true;
                    unite(dirty, old);
                    if (alive(e, lc))
                        unite(dirty, e.line(lc).archived_bounds);
                }
            }
        }
        if (!result.performed) {
            if (pen)
                pen->unchanged_graph = verified;
            return result;
        }
    } else {
        std::vector<End> ends;
        for (auto p : targets) {
            use(p);
            const auto ids = e.owner.lines;
            for (auto id : ids) {
                const auto start = endpoint(e, id, true, p), end = endpoint(e, id, false, p);
                const bool first = scope.point(pos(e, start.vertex), budget) && !attached(e, start),
                           last = scope.point(pos(e, end.vertex), budget) && !attached(e, end);
                if (first != last) {
                    ends.push_back(first ? start : end);
                    if (history)
                        history->planes.insert(p);
                }
            }
        }
        if (ends.empty())
            return result;
        if (ends.size() == 1) {
            const auto end = ends.front();
            if (!join_end(end, 1600))
                return result;
            if (smooth && alive(e, end.line))
                smooth_width(e, end.line, end.start, smooth);
        } else {
            std::uint32_t x{}, y{};
            for (const auto& end : ends) {
                const auto v = pos(e, end.vertex);
                x += std::uint32_t(v.x);
                y += std::uint32_t(v.y);
            }
            const auto count = int(ends.size());
            const P mean{std::bit_cast<std::int32_t>(x) / count, std::bit_cast<std::int32_t>(y) / count};
            for (auto end : ends) {
                use(end.plane);
                e.vertex(end.vertex).x = mean.x;
                e.vertex(end.vertex).y = mean.y;
                const auto old = e.line(end.line).archived_bounds;
                if (smooth)
                    smooth_width(e, end.line, end.start, smooth);
                normalize(e, end.line, planes);
                unite(dirty, old);
                if (alive(e, end.line))
                    unite(dirty, e.line(end.line).archived_bounds);
            }
            if (ends.size() == 2 && ends[0].plane == ends[1].plane) {
                use(ends[0].plane);
                merge(e, endpoint(e, ends[0].line, ends[0].start, ends[0].plane),
                      endpoint(e, ends[1].line, ends[1].start, ends[1].plane), planes);
                if (s.smooth_line && alive(e, ends[0].line) && !e.line(ends[0].line).members.empty())
                    vector_smooth_detail::smooth(e, ends[0].line, 4, 1, false, scope, planes, dirty);
                if (alive(e, ends[0].line))
                    unite(dirty, e.line(ends[0].line).archived_bounds);
            }
        }
        if (history) {
            if (ends.size() > 1)
                history->display = dirty;
            else if (alive(e, ends.front().line)) {
                const auto after = e.line(ends.front().line).archived_bounds;
                unite(history->display, after);
                unite(dirty, after);
            }
        }
        result.performed = true;
        result.connectors = ends.size();
    }
    e.owner.publish(layer.planes[current], nullptr);
    if (pen)
        pen->raw = dirty;
    if (history) {
        history->raw = dirty;
        history->after.emplace(std::move(a));
        layer.specific = history->after->wire();
        charge(storage, history->after->retained_bytes(), retas::capacity::bytes,
               "JointLine history result storage limit");
        budget.charge(layer.specific.size());
    } else if (typed) {
        pen->after.emplace(std::move(a));
        layer.specific = pen->after->wire();
        charge(storage, pen->after->retained_bytes(), retas::capacity::bytes,
               "Joined pen archive exceeds storage limit");
    } else
        layer.specific = encode_vector_line_archive(a);
    std::uint64_t output = layer.specific.size();
    for (const auto& p : layer.planes)
        charge(output, p.specific.size(), retas::capacity::section, "JointLine vector output wire limit");
    if (output > retas::capacity::section)
        throw std::length_error("JointLine vector output wire limit");
    budget.charge();
    result.storage_changed = layer.specific != original.specific;
    for (std::size_t i = 0; i < layer.planes.size(); ++i)
        result.storage_changed |= layer.planes[i].specific != original.planes[i].specific;
    const auto display = history ? history->display : dirty;
    if (display.left < display.right && display.top < display.bottom)
        result.dirty = damage(display);
    if (pen)
        pen->storage = storage;
    if (history) {
        history->verify_endpoint_output = e.verify_endpoint_output;
        history->work = work;
    }
    original = std::move(layer);
    return result;
}
}  // namespace retas::vector_joint_detail
