#include "retas/capacity.hpp"
#include "raster_stroke_constraints.hpp"
#include "retas/vector_ruler_render.hpp"
#include "../../vector/geometry/vector_curve_query.hpp"
#include "retas/numeric.hpp"
#include <algorithm>
#include <cmath>
#include <deque>

namespace retas {
namespace {
using P = VectorFaceVertex;
using Curve = vector_probe_detail::Curve;
using Budget = vector_probe_detail::Budget;
using numeric_detail::binary64;
int integer(double n) {
    if (!std::isfinite(n) || n < -134217727 || n > 134217727)
        throw std::invalid_argument("Stroke constraint coordinate exceeds raw domain");
    return int(n);
}
float f32(double n) {
    return float(binary64(n));
}
P raw(Point p) {
    return {integer(std::floor(binary64(p.x * 16))), integer(std::floor(binary64(p.y * 16)))};
}
Curve curve(const VectorLineSpan& s) {
    return {{integer(s.start.x), integer(s.start.y)},
            {integer(s.control.x), integer(s.control.y)},
            {integer(s.end.x), integer(s.end.y)},
            s.linear};
}
bool inside(VectorBounds b, P p, int radius) {
    return std::int64_t(b.left) - radius <= p.x && std::int64_t(b.top) - radius <= p.y &&
           std::int64_t(b.right) + radius > p.x && std::int64_t(b.bottom) + radius > p.y;
}
using Hit = raster_constraint_detail::PathHit;
std::optional<Hit> nearest(const RasterStrokeRulerPath& path, P p, int radius, std::int64_t best, Budget budget) {
    if (!inside(path.gate, p, radius))
        return {};
    std::optional<Hit> result;
    for (std::size_t physical = 0; physical < path.line.spans.size(); ++physical) {
        budget.charge(128);
        const auto i = path.pick_order.empty() ? physical : path.pick_order.at(physical);
        const auto& s = path.line.spans.at(i);
        if (const auto m = path.model_bounds.find(s.model_index);
            m != path.model_bounds.end() && !inside(m->second, p, radius))
            continue;
        const auto c = curve(s);
        const auto h = vector_query_detail::nearest(c, p, budget);
        const auto dx = std::int64_t(p.x) - h.point.x, dy = std::int64_t(p.y) - h.point.y, d = dx * dx + dy * dy;
        // 59F180 replaces on equality, retaining native forward traversal ties.
        if (d <= best) {
            best = d;
            result = Hit{i, h.parameter, h.point, d};
        }
    }
    return result;
}
std::vector<P> path_points(const RasterStrokeRulerPath& path, Hit first, Hit last, Budget budget,
                           StylosInputPlatform platform = StylosInputPlatform::Win32) {
    const auto count = path.line.spans.size();
    const auto reversed = [&](std::size_t i) { return !path.reversed.empty() && path.reversed.at(i); };
    const bool forward = first.span < last.span ||
                         (first.span == last.span && (reversed(first.span) ? first.t >= last.t : first.t <= last.t));
    const auto walk = [&](bool direction, bool wrap) {
        std::vector<P> out;
        auto index = first.span;
        float t = first.t;
        for (std::size_t visit = 0; visit <= count; ++visit) {
            const bool increasing = direction != reversed(index);
            const bool end = index == last.span && (!wrap || visit > 0 || (increasing ? t <= last.t : t >= last.t));
            const float target = end ? last.t : direction ? 1.f : 0.f;
            const auto c = curve(path.line.spans[index]);
            const auto a = vector_probe_detail::node_position(c, t, budget),
                       z = vector_probe_detail::node_position(c, target, budget);
            const auto append = [&](P p) {
                budget.charge(32);
                if (out.size() >= retas::capacity::count - 2)
                    throw std::length_error("Ruler path sample count overflow");
                out.push_back(p);
            };
            append(a);
            // 5A31A0 samples by endpoint chord,256 raw units, with F32 t.
            const auto distance = std::hypot(double(z.x) - a.x, double(z.y) - a.y);
            const int n = distance > 256 ? integer(std::trunc(distance)) / 256 : 0;
            const float step = platform == StylosInputPlatform::MacI386 ? (target - t) / float(n + 1)
                                                                        : f32(binary64((double(target) - t) / (n + 1)));
            for (int k = 0; k < n; ++k) {
                t = f32(binary64(double(t) + step));
                append(vector_probe_detail::node_position(c, t, budget));
            }
            if (end) {
                append(z);
                return out;
            }
            // The old SC supplies the next parameter, even across an MC
            // boundary where the new selector reverses its physical order.
            t = increasing ? 0.f : 1.f;
            index = direction ? (index + 1) % count : (index + count - 1) % count;
        }
        throw std::invalid_argument("Disconnected ruler path");
    };
    auto out = walk(forward, false);
    if (path.closed && out.size() > 1) {
        double traversed = 0, total = 0;
        // 5A3700 measures each emitted vertex from its retained first point.
        for (std::size_t i = 1; i < out.size(); ++i)
            traversed += std::hypot(double(out[i].x) - out[0].x, double(out[i].y) - out[0].y);
        for (const auto& s : path.line.spans)
            total += vector_probe_detail::four_chord_length(curve(s), budget);
        if (2 * traversed > total)
            out = walk(!forward, true);
    }
    return out;
}
std::optional<P> overlay(const RasterStrokeConstraints& c, P p, bool begin,
                         StylosInputPlatform platform = StylosInputPlatform::Win32, std::uint64_t* visited = nullptr) {
    const auto convert = [&](int n, double origin) {
        const auto v = binary64(double(n) / 16 + origin);
        return integer(begin ? std::trunc(v) : std::floor(v));
    };
    const auto hit = snap_to_overlays(c.guide, c.grid, {convert(p.x, c.owner_origin.x), convert(p.y, c.owner_origin.y)},
                                      c.document_dpi, c.zoom, c.overlays, platform, visited);
    if (!hit)
        return {};
    return raw({double(hit->point.x) - c.owner_origin.x, double(hit->point.y) - c.owner_origin.y});
}
}  // namespace
RasterStrokeConstraints capture_raster_stroke_constraints(const DocumentData& data, const GuideState& guide,
                                                          const GridState& grid, SnapSettings settings, Point origin,
                                                          double zoom) {
    RasterStrokeConstraints out{guide, grid, settings, data.base.dpi, zoom, origin, {}};
    if (!std::isfinite(zoom) || zoom <= 0)
        throw std::invalid_argument("Invalid constraint zoom");
    if (!settings.rulers)
        return out;
    std::size_t span_count = 0;
    for (const auto& layer : data.layers) {
        if (layer.family != 0x40004000 || !layer.common.flags[1])
            continue;
        const auto planes = decode_vector_ruler_geometries(layer);
        const auto dx = 16. * (layer.common.x - origin.x), dy = 16. * (layer.common.y - origin.y);
        const auto bound = [&](VectorBounds b) {
            return VectorBounds{integer(b.left + dx), integer(b.top + dy), integer(b.right + dx),
                                integer(b.bottom + dy)};
        };
        for (std::size_t i = 0; i < planes.size(); ++i) {
            if (!layer.planes[i].common.flags[1])
                continue;
            const auto& plane = planes[i];
            for (const auto& command : plane.commands) {
                if (command.stroke < 0)
                    continue;
                const auto& source = plane.lines.strokes.at(std::size_t(command.stroke));
                if ((span_count += source.spans.size()) > retas::capacity::count ||
                    out.rulers.size() >= retas::capacity::count)
                    throw std::length_error("Ruler constraints count overflow");
                RasterStrokeRulerPath path;
                path.gate = bound(command.gate);
                path.line.line_index = source.line_index;
                // Constraint geometry never consumes width chains or endpoint
                // decorations. Do not duplicate them for repeated commands.
                path.line.spans.reserve(source.spans.size());
                for (const auto& original : source.spans) {
                    VectorLineSpan span;
                    span.start = original.start;
                    span.control = original.control;
                    span.end = original.end;
                    span.linear = original.linear;
                    span.model_index = original.model_index;
                    span.subcurve_index = original.subcurve_index;
                    for (auto* p : {&span.start, &span.control, &span.end}) {
                        p->x = integer(p->x + dx);
                        p->y = integer(p->y + dy);
                    }
                    if (const auto m = plane.model_bounds.find(span.model_index); m != plane.model_bounds.end())
                        path.model_bounds.emplace(m->first, bound(m->second));
                    path.line.spans.push_back(std::move(span));
                }
                path.closed = !path.line.spans.empty() && path.line.spans.front().start == path.line.spans.back().end;
                out.rulers.push_back(std::move(path));
            }
        }
    }
    return out;
}
namespace raster_constraint_detail {
P StrokeConstraint::press(ContinuousViewPoint client, P original, Budget budget) {
    if (!guides_)
        return original;
    const auto& c = guides_->geometry;
    const auto& viewport = guides_->viewport;
    const auto mapper = viewport.layer_move_mapper();
    const auto doc = mapper.map_continuous(client);
    if (c.overlays.rulers && !c.rulers.empty()) {
        double radius = binary64(32 / c.zoom);
        for (std::size_t begin = 0; begin < c.rulers.size();) {
            const int raw_radius = integer(std::trunc(binary64(radius * 16)));
            std::int64_t best = std::int64_t(raw_radius) * raw_radius;
            std::size_t end = begin;
            for (; end < c.rulers.size() && c.rulers[end].layer_index == c.rulers[begin].layer_index; ++end) {
                budget.charge();
                // 60D840 converts the original press to the ruler plane toward zero.
                const auto& ruler = c.rulers[end];
                const auto coord = [&](double document, double origin, int offset) {
                    const double ruler_origin = binary64(origin + double(offset) / 16);
                    return integer(std::trunc(binary64((document - ruler_origin) * ruler.ruler_units)));
                };
                const P probe{coord(doc.x, c.owner_origin.x, ruler.owner_offset.x),
                              coord(doc.y, c.owner_origin.y, ruler.owner_offset.y)};
                if (auto h = nearest(ruler, probe, raw_radius, best, budget)) {
                    best = h->distance;
                    anchor_ = *h;
                    path_ = end;
                }
            }
            if (path_)
                radius = binary64(std::sqrt(double(anchor_.distance)) / 16);
            begin = end;
        }
        if (path_) {
            const auto& ruler = c.rulers[*path_];
            const auto page = [&](int raw_value, double origin, int offset) {
                return binary64(binary64(double(raw_value) / ruler.ruler_units) +
                                binary64(origin + double(offset) / 16));
            };
            const auto projected =
                viewport.project_document({page(anchor_.point.x, c.owner_origin.x, ruler.owner_offset.x),
                                           page(anchor_.point.y, c.owner_origin.y, ruler.owner_offset.y)});
            const auto origin = viewport.origin();
            const auto snapped = mapper.map_continuous({projected.x + origin.x, projected.y + origin.y});
            return raw({snapped.x - c.owner_origin.x, snapped.y - c.owner_origin.y});
        }
    }
    if (c.overlays.guides || c.overlays.grid) {
        const auto probe = mapper.map(truncate_view_point(client.x, client.y));
        std::uint64_t visited{};
        const auto hit =
            snap_to_overlays(c.guide, c.grid, probe, c.document_dpi, c.zoom, c.overlays, platform_, &visited);
        budget.charge(visited + 1);
        if (hit) {
            const auto projected = viewport.snap_client_point(hit->point);
            const auto snapped = mapper.map_continuous({double(projected.x), double(projected.y)});
            overlay_ = true;
            return raw({snapped.x - c.owner_origin.x, snapped.y - c.owner_origin.y});
        }
    }
    return original;
}
std::vector<P> StrokeConstraint::trace(P p, Budget budget) {
    const auto& path = guides_->geometry.rulers[*path_];
    // Held samples walk the stored ruler path. 53DA40 offsets the probe;
    // its generated point array is delivered to the sampler in ruler raw units.
    const P probe{integer(double(p.x) + path.tracking_offset.x), integer(double(p.y) + path.tracking_offset.y)};
    const auto hit = nearest(path, probe, 32767, INT32_MAX, budget);
    if (!hit)
        return {};
    auto points = path_points(path, anchor_, *hit, budget, platform_);
    anchor_ = *hit;
    return points;
}
P StrokeConstraint::snap(P point, P on_miss, Budget budget) const {
    if (path_) {
        const auto& path = guides_->geometry.rulers[*path_];
        const auto d = path.tracking_offset;
        const P probe{integer(double(point.x) + d.x), integer(double(point.y) + d.y)};
        if (const auto h = nearest(path, probe, 32767, INT32_MAX, budget))
            return {integer(double(h->point.x) - d.x), integer(double(h->point.y) - d.y)};
        return on_miss;
    }
    if (overlay_) {
        std::uint64_t visited{};
        const auto hit = overlay(guides_->geometry, point, false, platform_, &visited);
        budget.charge(visited + 1);
        return hit.value_or(on_miss);
    }
    return point;
}
std::vector<vector_mask_detail::StrokeSample> packets(const RasterStrokeConstraints& c, std::uint32_t flags,
                                                      std::span<const VectorBrushStrokeSample> input, bool pressure,
                                                      bool smooth, Budget budget) {
    using Sample = vector_mask_detail::StrokeSample;
    if (input.empty() || input.size() > retas::capacity::count || flags > 3 || !std::isfinite(c.zoom) || c.zoom <= 0 ||
        !std::isfinite(c.document_dpi) || c.document_dpi <= 0)
        throw std::invalid_argument("Invalid captured stroke constraints");
    for (const auto& v : input) {
        budget.charge(16);
        if (!std::isfinite(v.pressure) || v.pressure < 0 || v.pressure > 1)
            throw std::invalid_argument("Invalid constraint pressure");
        (void)raw({v.client.x, v.client.y});
    }
    P down = raw({input.front().client.x, input.front().client.y});
    int mode = 0;
    std::size_t path_index = 0;
    Hit anchor;
    if (flags & 1) {
        const int radius = integer(std::trunc(512 / c.zoom));
        std::int64_t best = std::int64_t(radius) * radius;
        for (std::size_t i = 0; i < c.rulers.size(); ++i)
            if (auto h = nearest(c.rulers[i], down, radius, best, budget)) {
                best = h->distance;
                anchor = *h;
                path_index = i;
                mode = 1;
            }
        if (mode)
            down = anchor.point;
    }
    if (!mode && (flags & 2))
        if (const auto hit = overlay(c, down, true)) {
            down = *hit;
            mode = 2;
        }
    std::deque<std::pair<P, float>> ring;
    const auto average = [&](P p, float w) {
        if (!smooth)
            return std::pair{p, w};
        ring.push_back({p, w});
        if (ring.size() > 5)
            ring.pop_front();
        std::int64_t x = 0, y = 0;
        double sum = 0;
        for (auto i = ring.rbegin(); i != ring.rend(); ++i) {
            x += i->first.x;
            y += i->first.y;
            sum = binary64(sum + i->second);
        }
        return std::pair{P{int(x / std::int64_t(ring.size())), int(y / std::int64_t(ring.size()))},
                         f32(binary64(sum / ring.size()))};
    };
    float previous_pressure = pressure ? f32(input.front().pressure) : 1.f;
    (void)average(down, previous_pressure);
    std::optional<P> previous;
    int pending = smooth ? 2 : 1;
    std::vector<Sample> out;
    const auto emit = [&](P p, float w, int event) {
        budget.charge(32);
        if (out.size() >= retas::capacity::count)
            throw std::length_error("Constrained stroke count overflow");
        out.push_back({p, w, 0, event, 0});
    };
    const auto move = [&](P p, float strength) {
        budget.charge(64);
        auto [q, w] = average(p, strength);
        p = q;
        if (p != down && previous && p == *previous)
            return;
        if (!previous) {
            if (w >= 1)
                w = f32(binary64(double(w) / 256));
            previous = p;
        }
        std::vector<P> points;
        if (mode == 1) {
            auto h = nearest(c.rulers[path_index], p, 32767, INT32_MAX, budget);
            if (!h)
                return;
            points = path_points(c.rulers[path_index], anchor, *h, budget);
            anchor = *h;
        } else {
            if (mode == 2)
                if (const auto hit = overlay(c, p, false))
                    p = *hit;
            points = {*previous, p};
        }
        const float step = points.size() > 2 ? f32(binary64((double(w) - previous_pressure) / (points.size() - 1))) : 0;
        float value = points.size() > 2 ? f32(binary64(double(previous_pressure) + step)) : w;
        for (std::size_t i = 1; i < points.size(); ++i) {
            if (i > 1)
                value = f32(binary64(double(value) + step));
            const auto next = points[i];
            if (next != *previous) {
                int event = 0;
                if (pending && !--pending)
                    event = 1;
                if (!pending)
                    emit(next, value, event);
            }
            previous = next;
            previous_pressure = value;
        }
    };
    for (std::size_t i = 1; i + 1 < input.size(); ++i)
        move(raw({input[i].client.x, input[i].client.y}), pressure ? f32(input[i].pressure) : 1.f);
    Point release{input.back().client.x, input.back().client.y};
    P last = raw(release);
    float strength = pressure ? 0.f : 1.f;
    if (last == down) {
        release.x = binary64(release.x + .2);
        last = raw(release);
        strength = previous_pressure;
    }
    for (int i = 0; i < 4; ++i)
        move(last, strength);
    auto final = average(last, strength);
    last = final.first;
    strength = final.second;
    if (mode == 1) {
        if (const auto hit = nearest(c.rulers[path_index], last, 32767, INT32_MAX, budget))
            last = hit->point;
        else
            last = previous.value_or(down);
    } else if (mode == 2) {
        if (const auto hit = overlay(c, last, false))
            last = *hit;
        else
            last = previous.value_or(down);
    }
    if (last == down)
        last.x = integer(double(last.x) + 2);
    if (pending)
        emit(down, strength, 1);
    emit(last, strength, 2);
    return out;
}
}  // namespace raster_constraint_detail
}  // namespace retas
