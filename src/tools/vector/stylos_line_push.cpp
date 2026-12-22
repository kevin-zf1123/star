#include "retas/capacity.hpp"
#include "retas/stylos_line_push.hpp"
#include "retas/numeric.hpp"
#include "../../document/modal_document_guard.hpp"
#include "../../vector/geometry/vector_curve_math.hpp"
#include "../../vector/geometry/vector_curve_query.hpp"
#include "../../document/vector_draw_history.hpp"
#include "../../vector/edit/vector_graph_edit.hpp"
#include "../../vector/vector_tool_output_admission.hpp"
#include "../../vector/geometry/vector_temporary_coordinates.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

namespace retas {
namespace {
using namespace vector_graph_detail;
using numeric_detail::binary64;
constexpr std::uint64_t storage_limit = retas::capacity::bytes, work_limit = retas::capacity::counter;
constexpr int coordinate_limit = 134217727;

void require_point(P p) {
    if (std::abs(std::int64_t(p.x)) > coordinate_limit || std::abs(std::int64_t(p.y)) > coordinate_limit)
        throw std::invalid_argument("Line Push coordinate exceeds drawing domain");
}
int coordinate(std::int64_t n) {
    if (n < -coordinate_limit || n > coordinate_limit)
        throw std::invalid_argument("Line Push displacement exceeds drawing domain");
    return int(n);
}
int shift(int x, int delta) {
    return coordinate(std::int64_t(x) + delta);
}
void shift_pair(int& x, int& y, P delta) {
    x = shift(x, delta.x);
    y = shift(y, delta.y);
}
int shift_cached(int value, int delta) {
    return std::bit_cast<std::int32_t>(std::bit_cast<std::uint32_t>(value) + std::uint32_t(delta));
}
void shift_cached_pair(int& x, int& y, P delta) {
    x = shift_cached(x, delta.x);
    y = shift_cached(y, delta.y);
}
void shift_bounds(VectorBounds& b, P d) {
    shift_cached_pair(b.left, b.top, d);
    shift_cached_pair(b.right, b.bottom, d);
}
P vertex_position(Editor& e, int id) {
    const auto& v = e.vertex(id);
    return {v.x, v.y};
}
P xy(const VectorCrosspoint& cp, std::size_t k) {
    return {std::bit_cast<int>(cp.words[k]), std::bit_cast<int>(cp.words[k + 1])};
}
void store_xy(VectorCrosspoint& cp, std::size_t k, P p) {
    cp.words[k] = std::bit_cast<unsigned>(p.x);
    cp.words[k + 1] = std::bit_cast<unsigned>(p.y);
}
struct Tip {
    int model, vertex, sub, lane;
    P pivot, anchor0, anchor1;
    float heading;
};
struct Target {
    int line{};
    std::vector<double> weights;
    // Pinch stores the press-time arc positions and geometry. Pressure
    // can then change the falloff without drifting on successive packets.
    double grab{};
    std::vector<P> original;
    std::array<std::optional<Tip>, 2> tips;
};
int terminal_vertex(Editor& e, const VectorLineMember& m, bool first) {
    const auto& model = e.model(m.model);
    if (model.subcurves.empty())
        throw std::invalid_argument("Line Push requires nonempty model members");
    const bool head = first == bool(m.selector);
    const auto& s = e.sub(head ? model.subcurves.front() : model.subcurves.back());
    return head ? s.vertex_a : s.vertex_b;
}
float tip_heading(P p, const VectorSubcurve& s, StylosInputPlatform platform) {
    return vector_curve_detail::heading({double(p.x), double(p.y)}, {double(s.control_x), double(s.control_y)},
                                        platform);
}
std::optional<Tip> capture_tip(Editor& e, const VectorLineMember& m, bool first) {
    const auto& model = e.model(m.model);
    const int lane = first ? 0 : 1;
    if (!(model.flags & (first ? 0x10u : 0x20u)) || model.crosspoints[lane] < 0)
        return {};
    if (model.subcurves.empty())
        throw std::invalid_argument("Line Push endpoint has no subcurve");
    const int sc = (first == bool(m.selector)) ? model.subcurves.front() : model.subcurves.back();
    const auto& s = e.sub(sc);
    const int id = first ? s.vertex_a : s.vertex_b;
    const P p = vertex_position(e, id);
    const auto& cp = e.value(e.a.crosspoints, model.crosspoints[lane]);
    return Tip{m.model, id, sc, lane, p, xy(cp, 4), xy(cp, 12), tip_heading(p, s, e.platform)};
}
void restore_tip(Editor& e, const Tip& tip) {
    const auto& model = e.model(tip.model);
    if (model.crosspoints[tip.lane] < 0)
        return;
    const auto p = vertex_position(e, tip.vertex);
    const float heading = tip_heading(p, e.sub(tip.sub), e.platform);
    const double radians = binary64(double(float(heading - tip.heading)) * (std::numbers::pi / 180.));
    const auto cosine = std::cos(radians), sine = std::sin(radians);
    // Native Rotate is left-multiplied about the old pivot. Transfer is
    // another matrix operation before either absolute point is evaluated.
    const double x0 = binary64(binary64(binary64(-tip.pivot.x * cosine) + binary64(tip.pivot.y * sine)) + tip.pivot.x);
    const double y0 = binary64(binary64(binary64(-tip.pivot.x * sine) - binary64(tip.pivot.y * cosine)) + tip.pivot.y);
    const double tx = binary64(x0 + double(p.x - tip.pivot.x)), ty = binary64(y0 + double(p.y - tip.pivot.y));
    const auto rotate = [&](P q) {
        const double x = binary64(binary64(q.x * cosine) - binary64(q.y * sine));
        const double y = binary64(binary64(q.x * sine) + binary64(q.y * cosine));
        return P{coordinate(integer(binary64(x + tx))), coordinate(integer(binary64(y + ty)))};
    };
    auto& cp = e.value(e.a.crosspoints, model.crosspoints[tip.lane]);
    store_xy(cp, 4, rotate(tip.anchor0));
    store_xy(cp, 12, rotate(tip.anchor1));
    store_xy(cp, 8, p);
}
void insert_grab(Editor& e, vector_query_detail::LineBodyHit& hit, double reach) {
    const auto source = e.sub(hit.sub);
    auto& model = e.model(source.model);
    if (model.flags & 1) {
        // Convert unused controls to neutral midpoints before bending.
        for (int id : model.subcurves) {
            auto& c = e.sub(id);
            auto left = vertex_position(e, c.vertex_a), right = vertex_position(e, c.vertex_b);
            c.control_x = int((std::int64_t(left.x) + right.x) / 2);
            c.control_y = int((std::int64_t(left.y) + right.y) / 2);
        }
        model.flags &= ~1u;
    }
    const auto slot = std::ranges::find(model.subcurves, hit.sub);
    if (slot == model.subcurves.end())
        throw std::invalid_argument("brush.stale");
    auto pos = std::size_t(slot - model.subcurves.begin());
    const auto arc = e.resolved_curve(model, e.sub(hit.sub));
    const double length = vector_probe_detail::insertion_length(arc, e.budget, e.platform);
    if (!(length > 0))
        return;
    // On a long straight span a single new vertex leaves both adjacent
    // controls beyond the reach of a small nib. Add only the missing
    // shoulders, plus a contact at the exact grab. Work in stored order.
    double begin = 0;
    int current = hit.sub;
    const auto at = hit.t;
    for (double factor : {-1., -.5, -.125, 0., .125, .5, 1.}) {
        const double t = at + factor * reach / length;
        if (t <= begin || t >= 1.)
            continue;
        auto local = float((t - begin) / (1. - begin));
        if (local <= 0 || local >= 1)
            continue;
        const auto& s = e.sub(current);
        const auto p = vector_probe_detail::node_position(e.resolved_curve(model, s), local, e.budget, e.platform);
        const auto a = vertex_position(e, s.vertex_a), b = vertex_position(e, s.vertex_b);
        if (std::hypot(double(p.x) - a.x, double(p.y) - a.y) < 8 ||
            std::hypot(double(p.x) - b.x, double(p.y) - b.y) < 8)
            continue;
        const auto prior = current;
        split_subcurve(e, current, local, p, true);
        const auto left = model.subcurves.at(pos);
        current = model.subcurves.at(++pos);
        if (hit.sub == prior) {
            if (t >= at) {
                hit.sub = left;
                hit.t = std::clamp(float((at - begin) / (t - begin)), 0.f, 1.f);
            } else {
                hit.sub = current;
                hit.t = std::clamp(float((at - t) / (1. - t)), 0.f, 1.f);
            }
        }
        begin = t;
    }
}
double falloff(double position, double grab, double length, LinePushMode mode, double reach) {
    const double remaining = binary64(length - grab);
    const bool left = position < grab;
    const bool fixed = mode == LinePushMode::FixedEnds ||
                       (mode == LinePushMode::FixedFarEnd && (left ? grab > remaining : grab <= remaining));
    const double limit = fixed ? std::min(reach, left ? grab : remaining) : reach;
    const double offset = std::abs(binary64(position - grab));
    if (offset >= limit)
        return 0;
    const double w = std::cos(binary64(binary64(offset / limit) * (std::numbers::pi / 2.)));
    return (!fixed || reach * .5 < limit) ? binary64(w * w) : w;
}
// 56E6D0 / 4A3DD0 stores path distance at the first vertex and at each
// half-subcurve and following vertex, in logical LC-member order.
void weights(Editor& e, Target& target, const vector_query_detail::LineBodyHit& hit, LinePushMode mode, double reach,
             bool pinch) {
    size_t count = 1;
    for (auto member : e.line(hit.line).members)
        count += 2 * e.model(member.model).subcurves.size();
    vector_material_detail::charge(e.storage, count * sizeof(double), storage_limit,
                                   "Line Push weights exceed storage");
    auto& values = target.weights;
    if (pinch) {
        vector_material_detail::charge(e.storage, count * sizeof(P), storage_limit,
                                       "Line Push geometry exceeds storage");
        target.original.reserve(count);
        target.original.push_back(vertex_position(e, terminal_vertex(e, e.line(hit.line).members.front(), true)));
    }
    values.reserve(count);
    values.push_back(0);
    double length = 0, grab = 0;
    for (auto member : e.line(hit.line).members) {
        auto& model = e.model(member.model);
        for (size_t n = 0; n < model.subcurves.size(); ++n) {
            e.budget.charge();
            const int sc = model.subcurves[member.selector ? n : model.subcurves.size() - 1 - n];
            const auto curve = e.resolved_curve(model, e.sub(sc));
            if (pinch) {
                auto& item = e.sub(sc);
                if (model.flags & 1) {
                    item.control_x = int((std::int64_t(curve.start.x) + curve.end.x) / 2);
                    item.control_y = int((std::int64_t(curve.start.y) + curve.end.y) / 2);
                }
                target.original.push_back({item.control_x, item.control_y});
                target.original.push_back(member.selector ? curve.end : curve.start);
            }
            const double span = vector_probe_detail::insertion_length(curve, e.budget, e.platform);
            if (sc == hit.sub)
                grab = binary64(length + binary64((member.selector ? double(hit.t) : 1. - hit.t) * span));
            const double half = binary64(.5 * span);
            values.push_back(length = binary64(length + half));
            values.push_back(length = binary64(length + half));
        }
        model.flags &= ~1u;
    }
    target.grab = grab;
    if (!pinch)
        for (auto& position : values)
            position = falloff(position, grab, length, mode, reach);
}
void deform(Editor& e, const Target& target, P delta, const std::map<int, size_t>& owners, LinePushMode mode,
            double reach) {
    const auto& line = e.line(target.line);
    size_t at{};
    const auto apply = [&](int& x, int& y) {
        e.budget.charge();
        double w = target.weights.at(at);
        if (!target.original.empty()) {
            auto p = target.original.at(at);
            x = p.x;
            y = p.y;
            if (mode == LinePushMode::FixedEnds && (at == 0 || at + 1 == target.weights.size()))
                w = 0;
            else
                w = falloff(w, target.grab, target.weights.back(), mode, reach);
        }
        ++at;
        if (w > 0)
            shift_pair(x, y, {integer(std::trunc(delta.x * w)), integer(std::trunc(delta.y * w))});
    };
    auto& first = e.vertex(terminal_vertex(e, line.members.front(), true));
    apply(first.x, first.y);
    for (auto member : line.members) {
        const auto& model = e.model(member.model);
        for (size_t n = 0; n < model.subcurves.size(); ++n) {
            auto& sc = e.sub(model.subcurves[member.selector ? n : model.subcurves.size() - 1 - n]);
            apply(sc.control_x, sc.control_y);
            auto& vertex = e.vertex(member.selector ? sc.vertex_b : sc.vertex_a);
            apply(vertex.x, vertex.y);
        }
    }
    vector_edit_detail::rebuild_line_endpoints(e.a, e.layer, target.line, owners, e.wire, e.nodes, e.refs, e.storage,
                                               e.budget.work, e.budget.stop, &e);
    for (const auto& tip : target.tips)
        if (tip)
            restore_tip(e, *tip);
    vector_geometry_detail::rebuild_line(e, target.line, true);
}
void translate(Editor& e, int id, P delta) {
    auto& line = e.line(id);
    auto& first = e.vertex(terminal_vertex(e, line.members.front(), true));
    shift_pair(first.x, first.y, delta);
    for (auto member : line.members) {
        auto& model = e.model(member.model);
        for (int sc : model.subcurves) {
            e.budget.charge();
            auto& s = e.sub(sc);
            auto& v = e.vertex(member.selector ? s.vertex_b : s.vertex_a);
            shift_pair(v.x, v.y, delta);
            shift_pair(s.control_x, s.control_y, delta);
        }
        for (int cp : model.crosspoints)
            if (cp >= 0) {
                auto& c = e.value(e.a.crosspoints, cp);
                // 590850 translates all five stored pairs, including inactive slots.
                for (int k = 4; k < 14; k += 2) {
                    c.words[k] += std::uint32_t(delta.x);
                    c.words[k + 1] += std::uint32_t(delta.y);
                }
            }
        for (size_t k = 0; k < model.scalars.size(); k += 2)
            shift_cached_pair(model.scalars[k], model.scalars[k + 1], delta);
    }
    shift_bounds(line.archived_bounds, delta);
}
Rect damage(VectorBounds box, const CommonElement& owner, double child_dpi) {
    if (box.left >= box.right || box.top >= box.bottom)
        return {};
    const double scale = owner.resolution / child_dpi;
    const int x = integer(std::trunc(box.left * scale) + owner.x - 2),
              y = integer(std::trunc(box.top * scale) + owner.y - 2);
    const int r = integer(std::trunc(box.right * scale) + owner.x + 3),
              b = integer(std::trunc(box.bottom * scale) + owner.y + 3);
    return {x, y, integer(double(r) - x), integer(double(b) - y)};
}
}  // namespace

bool can_stylos_line_push(const DocumentData& d) noexcept {
    if (d.current_layer < 0 || size_t(d.current_layer) >= d.layers.size() || !d.active_plane())
        return false;
    const auto& l = d.layers[size_t(d.current_layer)];
    // Drawing and Correction are operable in the Stylos class table.
    // The shared file reader records the separate PaintMan operability table.
    return !l.opaque && vector_graph_detail::drawing_owner(l) && l.common.flags[1] && !l.common.flags[0] &&
           d.active_plane()->common.flags[1];
}

struct StylosLinePushSession::State {
    Document& doc;
    DocumentData source, candidate;
    vector_draw_history_detail::DrawingChange history;
    VectorLineArchive graph;
    std::unique_ptr<vector_graph_detail::Editor> editor;
    std::map<int, size_t> owners;
    std::vector<Target> targets;
    std::uint64_t generation, selection_generation, wire{}, nodes{}, refs{}, storage{}, work{}, source_bytes{};
    size_t layer_index, plane_index;
    LinePushMode mode;
    P previous, anchor;
    bool pinch{}, pressure_enabled{}, join_on_release{};
    double maximum_reach{}, pressure{1.};
    VectorBounds initial{}, all_damage{};
    bool preview_dirty{};

    State(Document& document, const LinePushSettings& settings, bool metric, P press, StylosInputPlatform platform,
          std::stop_token stop)
        : doc(document), generation(doc.state_generation()), selection_generation(doc.region_selection_generation()),
          layer_index(size_t(doc.data.current_layer)), plane_index(0), mode(settings.mode), previous(press),
          anchor(press) {
        require_point(press);
        modal_detail::poll(stop);
        if (!can_stylos_line_push(doc.data) || doc.has_floating_selection() || doc.has_floating_transform() ||
            doc.has_frame_move() || doc.has_vanishing_point_move())
            throw std::invalid_argument("Line Push requires an editable drawing child and settled artwork");
        if (static_cast<unsigned>(mode) > 3 || settings.power < 0 || settings.power > 5792)
            throw std::invalid_argument("Invalid Line Push mode or strength");
        if (settings.pinch_level < 0 || settings.pinch_level > 100)
            throw std::invalid_argument("brush.target");
        pinch = settings.pinch_level && mode != LinePushMode::Translate;
        join_on_release = pinch && settings.connect && mode != LinePushMode::FixedEnds;
        pressure_enabled = pinch && settings.pressure;
        maximum_reach = pinch ? 16. * std::max(1., .4 * settings.pinch_level * settings.pinch_level)
                              : 64. * settings.power * settings.power;
        const auto& live = doc.data.layers[layer_index];
        const auto* plane = doc.data.active_plane();
        if (!(live.common.resolution > 0 && std::isfinite(live.common.resolution) && doc.data.base.dpi > 0 &&
              std::isfinite(doc.data.base.dpi)) ||
            plane->common.resolution != live.common.resolution * 16)
            throw std::invalid_argument("Invalid Line Push drawing resolution");
        const double raw =
            metric ? vector_temporary_detail::raw_millimeters(settings.area_mm, plane->common.resolution, platform)
                   : 16. * settings.area_px;
        if (!std::isfinite(raw) || raw < 0 || raw > 46340.5)
            throw std::invalid_argument("Line Push range exceeds drawing domain");
        const int radius =
            platform == StylosInputPlatform::Win32 ? *legacy_rt_double_to_int(raw) : int(std::round(raw));
        if (radius > 46340)
            throw std::invalid_argument("Line Push radius squared exceeds drawing domain");
        plane_index = size_t(live.current_plane);
        wire = drawing_wire_size(live);
        modal_detail::data_charge(doc.data, source_bytes);
        vector_material_detail::charge(storage, 3 * source_bytes, storage_limit, "Line Push snapshots exceed storage");
        vector_material_detail::charge(work, drawing_parse_work(live, stop), work_limit,
                                       "Line Push input exceeds work budget");
        source = modal_detail::frozen(doc.data, stop);
        candidate = source;
        auto& layer = candidate.layers[layer_index];
        history.before.emplace(layer);
        graph = history.before->graph();
        vector_material_detail::charge(
            storage, history.before->retained_bytes() + vector_draw_history_detail::graph_storage(graph), storage_limit,
            "Line Push graph exceeds storage");
        auto counts = drawing_graph_size(graph, layer);
        nodes = counts.nodes;
        refs = counts.refs;
        owners = drawing_plane_owners(layer, graph, {work, stop}, storage);
        editor = std::make_unique<Editor>(graph, nullptr, layer, plane_index, wire, nodes, refs, storage, work, stop,
                                          retas::capacity::count);
        editor->use_drawing_limits();
        editor->platform = platform;
        // All LC hit tests precede deformation setup, which can clear linear flags.
        std::vector<vector_query_detail::LineBodyHit> hits;
        for (int lc : editor->owner.lines)
            if (auto h = vector_query_detail::nearest_on_line(*editor, lc, press, radius, radius * radius)) {
                vector_material_detail::charge(storage, 2 * (sizeof(Target) + sizeof(*h)), storage_limit,
                                               "Line Push hits exceed storage");
                hits.push_back(*h);
                unite(initial, editor->line(lc).archived_bounds);
            }
        if (pinch && settings.add_vertex)
            for (auto& h : hits)
                insert_grab(*editor, h, maximum_reach);
        for (const auto& h : hits) {
            Target t;
            t.line = h.line;
            const auto& line = editor->line(h.line);
            t.tips = {capture_tip(*editor, line.members.front(), true),
                      capture_tip(*editor, line.members.back(), false)};
            targets.push_back(std::move(t));
        }
        if (mode != LinePushMode::Translate)
            for (size_t i = 0; i < hits.size(); ++i)
                weights(*editor, targets[i], hits[i], mode, maximum_reach, pinch);
        all_damage = initial;
        preview_dirty = !hits.empty() && mode != LinePushMode::Translate;
        if (!current())
            throw std::logic_error("Line Push source changed during capture");
    }
    bool same_target() const {
        const auto* p = doc.data.active_plane();
        return generation == doc.state_generation() && selection_generation == doc.region_selection_generation() &&
               doc.data.current_layer == int(layer_index) && p &&
               p->common.runtime_identity == source.layers[layer_index].planes[plane_index].common.runtime_identity &&
               !doc.has_floating_selection() && !doc.has_floating_transform() && !doc.has_frame_move() &&
               !doc.has_vanishing_point_move();
    }
    bool current() const { return same_target() && modal_detail::data_same(source, doc.data); }
    Rect advance(P point, std::stop_token stop, double force = -1) {
        modal_detail::poll(stop);
        require_point(point);
        if (!same_target())
            throw std::logic_error("Line Push source changed during gesture");
        editor->budget.stop = stop;
        const auto old = pressure;
        if (pressure_enabled && force > 0 && std::isfinite(force))
            pressure = std::min(1., force);
        if (targets.empty() || (point == previous && old == pressure))
            return {};
        auto origin = pinch ? anchor : previous;
        const P delta{point.x - origin.x, point.y - origin.y};
        VectorBounds changed;
        for (auto& t : targets) {
            unite(changed, editor->line(t.line).archived_bounds);
            if (mode == LinePushMode::Translate)
                translate(*editor, t.line, delta);
            else
                deform(*editor, t, delta, owners, mode, maximum_reach * pressure);
            unite(changed, editor->line(t.line).archived_bounds);
        }
        previous = point;
        preview_dirty = true;
        unite(all_damage, changed);
        return damage(changed, candidate.layers[layer_index].common,
                      candidate.layers[layer_index].planes[plane_index].common.resolution);
    }
    LinePushResult release(P last, std::stop_token stop,
                           const std::function<void(const DocumentData&)>& prepare_display) {
        if (pinch && last == anchor)
            return {};
        advance(last, stop);
        if (!current())
            throw std::logic_error("Line Push source changed before release");
        if (targets.empty())
            return {};
        std::vector<LinePushResult::MovedEnd> moved;
        VectorBounds raw = initial;
        for (auto& t : targets) {
            if (!editor->find_value(graph.lines, t.line))
                continue;
            normalize(*editor, t.line, owners);
            if (auto* lc = editor->find_value(graph.lines, t.line)) {
                unite(raw, lc->archived_bounds);
                if (join_on_release && !lc->members.empty()) {
                    for (bool start : {true, false}) {
                        const auto& m = start ? lc->members.front() : lc->members.back();
                        auto pt = vertex_position(*editor, terminal_vertex(*editor, m, start));
                        if (pt != (start ? t.original.front() : t.original.back()))
                            moved.push_back({t.line, start, pt});
                    }
                }
            }
        }
        auto& layer = candidate.layers[layer_index];
        editor->owner.publish(layer.planes[plane_index], nullptr);
        editor.reset();
        owners.clear();
        targets.clear();
        history.after.emplace(std::move(graph));
        layer.specific = history.after->wire();
        history.work = work;
        const auto& old = source.layers[layer_index];
        bool changed =
            layer.specific != old.specific || layer.runtime_vector_high_water != old.runtime_vector_high_water;
        for (size_t p = 0; p < layer.planes.size(); ++p)
            changed |= layer.planes[p].specific != old.planes[p].specific;
        std::uint64_t held = 3 * source_bytes + history.before->retained_bytes() + history.after->retained_bytes();
        vector_tool_output_detail::admit_output(layer, nullptr, held, history.work, stop,
                                                vector_tool_output_detail::PaintProfile::StylosDrawing,
                                                &history.after->graph());
        unite(all_damage, raw);
        const auto region = damage(all_damage, layer.common, layer.planes[plane_index].common.resolution);
        if (prepare_display)
            prepare_display(candidate);
        if (!current())
            throw std::logic_error("Line Push target changed during display preparation");
        PreparedOwnerPublication guard{layer_index, source, [this] { return current(); }};
        if (raw.left < raw.right && raw.top < raw.bottom) {
            history.publish(doc, std::move(candidate), {raw.left, raw.top, raw.right, raw.bottom}, "Line Push", stop,
                            &guard, source_bytes);
            return {true, changed, true, region, std::move(moved)};
        }
        if (changed)
            doc.publish_prepared_without_history(std::move(candidate), generation, stop, false, {}, &guard);
        return {true, changed, false, region, std::move(moved)};
    }
};

StylosLinePushSession::StylosLinePushSession(Document& doc, const LinePushSettings& settings, bool metric, P press,
                                             StylosInputPlatform platform, std::stop_token stop)
    : state_(std::make_unique<State>(doc, settings, metric, press, platform, stop)) {
}
StylosLinePushSession::~StylosLinePushSession() = default;
bool StylosLinePushSession::hit() const noexcept {
    return state_ && !state_->targets.empty();
}
Rect StylosLinePushSession::move(P p, std::stop_token stop) {
    if (!state_)
        throw std::logic_error("Line Push gesture has ended");
    try {
        return state_->advance(p, stop);
    } catch (...) {
        cancel();
        throw;
    }
}
Rect StylosLinePushSession::move_with_pressure(P p, double force, std::stop_token stop) {
    if (!state_)
        throw std::logic_error("Line Push gesture has ended");
    try {
        return state_->advance(p, stop, force);
    } catch (...) {
        cancel();
        throw;
    }
}
const DocumentData& StylosLinePushSession::preview_data() {
    if (!state_)
        throw std::logic_error("Line Push gesture has ended");
    if (state_->preview_dirty) {
        state_->candidate.layers[state_->layer_index].specific = encode_vector_line_archive(state_->graph);
        state_->preview_dirty = false;
    }
    return state_->candidate;
}
LinePushResult StylosLinePushSession::finish(P p, std::stop_token stop,
                                             const std::function<void(const DocumentData&)>& prepare_display) {
    if (!state_)
        throw std::logic_error("Line Push gesture has ended");
    auto state = std::move(state_);
    return state->release(p, stop, prepare_display);
}
void StylosLinePushSession::cancel() noexcept {
    state_.reset();
}
}  // namespace retas
