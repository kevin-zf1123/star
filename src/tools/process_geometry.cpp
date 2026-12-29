#include "process_geometry.hpp"
#include "process_area.hpp"
#include "brush/vector_ink.hpp"
#include "../studio/drawing_planes.hpp"
#include "retas/vector_path_builder.hpp"
#include "retas/line_curve_tool.hpp"
#include "retas/shape_tool.hpp"
#include "retas/polyline_tool.hpp"
#include "retas/operations.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>
#include <numeric>

namespace retas::studio {
namespace {
constexpr double turn = 2 * std::numbers::pi;
using P = ToolPoint;
double distance(P a, P b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}
P between(P a, P b, double t) {
    return {std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t), std::lerp(a.pressure, b.pressure, t)};
}
P rotate(P center, double rx, double ry, double t) {
    return {center.x + rx * std::cos(t), center.y + ry * std::sin(t)};
}
int raw(double x) {
    if (!std::isfinite(x) || x < INT32_MIN || x > INT32_MAX)
        throw std::invalid_argument("brush.target");
    return int(std::round(x));
}
ToolPath ellipse(P c, double rx, double ry, unsigned sides = 0) {
    if (!(rx > 0 && ry > 0))
        return {};
    // Bound sagitta by the geometric grid used when encoding the DGA path.
    auto r = std::max(rx, ry);
    int n = sides ? int(sides)
                  : std::max(4, raw(std::ceil(std::numbers::pi / std::acos(std::max(-1., 1. - 1. / (16 * r))))));
    ToolPath out;
    for (int i = 0; i < n; ++i)
        out.push_back(rotate(c, rx, ry, turn * i / n - turn / 4));
    out.push_back(out.front());
    return out;
}
ToolPath curve(std::span<const P> path, bool cubic) {
    const P a = path.front(), b = path.back();
    if (path.size() <= 2)
        return {a, b};
    const auto c = cubic ? path[path.size() / 3] : path[path.size() / 2];
    const auto d = cubic ? path[2 * path.size() / 3] : c;
    const auto count = std::max(1, raw(std::ceil(std::sqrt((distance(a, c) + distance(c, d) + distance(d, b)) * 16))));
    ToolPath p;
    for (int i = 0; i <= count; ++i) {
        const auto t = double(i) / count;
        if (cubic) {
            auto m = between(c, d, t);
            p.push_back(between(between(between(a, c, t), m, t), between(m, between(d, b, t), t), t));
        } else
            p.push_back(between(between(a, c, t), between(c, b, t), t));
    }
    return p;
}
// Offset a polyline on its segment normals. Limit a miter near a reversal
// to keep a single acute corner from throwing the line across the page.
ToolPath parallel_path(std::span<const P> points, double offset) {
    ToolPath result;
    result.reserve(points.size());
    auto normal = [](P a, P b) {
        const auto length = distance(a, b);
        return length > 0 ? P{(b.y - a.y) / length, (a.x - b.x) / length} : P{};
    };
    for (std::size_t i = 0; i < points.size(); ++i) {
        auto p = points[i];
        auto next = normal(p, points[std::min(points.size() - 1, i + 1)]);
        auto prev = normal(points[i ? i - 1 : 0], p);
        if (!i || (prev.x == 0 && prev.y == 0))
            prev = next;
        if (i + 1 == points.size() || (next.x == 0 && next.y == 0))
            next = prev;
        auto den = 1. + prev.x * next.x + prev.y * next.y;
        if (den < 1e-8) {
            p.x += offset * prev.x;
            p.y += offset * prev.y;
        } else {
            auto bound = std::max(den, std::sqrt(2. * den) * .25);
            p.x += offset * (prev.x + next.x) / bound;
            p.y += offset * (prev.y + next.y) / bound;
        }
        result.push_back(p);
    }
    return result;
}
}  // namespace

static ToolPath tail_path(std::span<const P> path, const ProcessSettings& s) {
    if (path.size() < 2)
        return {};
    auto cfg = s;
    const bool divide = s.output == Output::Divide;
    int mode = divide ? s.parameters.cut_curve : s.parameters.tail_curve;
    if (!mode && s.input != Form::Polyline)
        return {path.front(), constrain_line(path.front(), path.back(), s.parameters)};
    cfg.input = Form::Polyline;
    cfg.output = Output::Outline;
    cfg.parameters.curve_kind = mode == 2 ? 1 : 0;
    cfg.parameters.close_path = false;
    return continuous_outline(path, cfg);
}
std::vector<ToolPath> construct_paths(std::span<const P> path, const ProcessSettings& s, std::size_t guide_budget,
                                      Rect frame) {
    if (path.empty())
        return {};
    auto a = path.front(), b = path.back();
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double r = std::hypot(dx, dy);
    if (!(std::isfinite(r) && r <= double(INT32_MAX) / 16))
        throw std::invalid_argument("brush.target");
    const auto copies = std::max(2u, s.copies);
    auto stride = [&](std::size_t vertices) {
        if (!guide_budget) {
            if (vertices > std::size_t(8u << 20) / copies)
                throw std::length_error("pointEntry.tooLong");
            return std::size_t(1);
        }
        auto shown = std::clamp<std::size_t>(guide_budget / std::max<std::size_t>(2, vertices), 1, copies);
        return (copies - 1) / shown + 1;
    };
    std::vector<ToolPath> out;
    if ((s.output == Output::Speed || s.output == Output::Focus) && !curve_input(s.input) &&
        std::ranges::any_of(path, [&](auto p) { return distance(p, a) > 1.e-6; }))
        return effect_lines(path, s, guide_budget, frame).lines;
    if (s.output == Output::Thought) {
        for (int i = 0; i < 3; ++i) {
            const double size = std::max(.1, s.parameters.tail_width.pixels(s.working_dpi)) * (3 - i) / 6.;
            out.push_back(ellipse(between(a, b, (i + .5) / 3), size, size));
        }
    } else if (s.output == Output::Tail) {
        auto spine = tail_path(path, s);
        if (spine.size() < 2)
            return {};
        auto width = std::max(.1, s.parameters.tail_width.pixels(s.working_dpi)) * .5;
        auto left = parallel_path(spine, width), right = parallel_path(spine, -width);
        ToolPath wedge;
        for (std::size_t i = 0; i < spine.size(); ++i)
            wedge.push_back(between(left[i], spine[i], double(i) / (spine.size() - 1)));
        for (std::size_t i = spine.size() - 1; i-- > 0;)
            wedge.push_back(between(right[i], spine[i], double(i) / (spine.size() - 1)));
        out.push_back(std::move(wedge));
    } else if (s.output == Output::Divide && path.size() > 1) {
        auto course = tail_path(path, s);
        const auto& v = s.parameters;
        const auto width = std::abs(dx) > std::abs(dy) ? v.down_gap : v.across_gap;
        const auto gap = v.default_gap ? 2. * s.diameter : width.pixels(s.working_dpi);
        const auto amount = .5 * gap;
        for (int k : {-1, 1})
            out.push_back(parallel_path(course, k * amount));
    } else if (s.output == Output::Focus) {
        // Rotate the actual specified curve around the focus. Keep the
        // central opening by dropping the innermost 22% of each spoke.
        ToolPath ray = curve_input(s.input) ? curve(path, s.input == Form::Cubic) : ToolPath{a, b};
        auto step = stride(ray.size());
        if (ray.size() == 2)
            ray[0] = between(a, b, .22);
        else if (ray.size() > 2) {
            const auto u = .22 * (ray.size() - 1);
            const auto n = std::size_t(u);
            ray[n] = between(ray[n], ray[n + 1], u - n);
            ray.erase(ray.begin(), ray.begin() + n);
        }
        for (std::size_t i = 0; i < copies; i += step) {
            const double t = turn * i / copies;
            auto co = std::cos(t), si = std::sin(t);
            auto& shape = out.emplace_back();
            shape.reserve(ray.size());
            for (auto v : ray)
                shape.push_back(
                    {a.x + co * (v.x - a.x) - si * (v.y - a.y), a.y + si * (v.x - a.x) + co * (v.y - a.y), v.pressure});
        }
    } else if (s.output == Output::Speed && path.size() > 1) {
        const auto shape = curve_input(s.input)        ? curve(path, s.input == Form::Cubic)
                           : s.input == Form::Polyline ? ToolPath(path.begin(), path.end())
                                                       : ToolPath{a, b};
        auto step = stride(shape.size());
        const double spacing = std::max(1., double(s.diameter) * 2);
        for (std::size_t i = 0; i < copies; i += step)
            out.push_back(parallel_path(shape, (i - .5 * (copies - 1)) * spacing));
    } else if (fixed_input(s.input))
        out.push_back(fixed_outline(path, s));
    else if (s.input == Form::Polyline)
        out.push_back(continuous_outline(path, s));
    else if (curve_input(s.input)) {
        auto constrained = ToolPath(path.begin(), path.end());
        constrained.back() = constrain_line(a, b, s.parameters);
        out.push_back(curve(constrained, s.input == Form::Cubic));
        if (s.parameters.close_path && distance(out.back().front(), out.back().back()) > 0)
            out.back().push_back(a);
    } else if (s.input == Form::Line)
        out.push_back({a, constrain_line(a, b, s.parameters)});
    else {
        out.emplace_back(path.begin(), path.end());
        if (s.output == Output::Frame || s.output == Output::Balloon || s.input == Form::Lasso)
            out.back().push_back(a);
    }
    return out;
}
PenAxes path_pose(std::span<const PenAxes> axes, Form form, std::size_t index, std::size_t count) {
    if (axes.empty())
        return {};
    if (axes.size() == 1 || count < 2 || index == 0)
        return axes.front();
    if (form == Form::Polyline || form == Form::Lasso || form == Form::Brush) {
        if (index < axes.size())
            return axes[index];
        auto last = axes.front();
        last.time_ns = axes.back().time_ns;
        return last;
    }
    if (index + 1 >= count)
        return axes.back();
    const auto a = axes.front(), b = axes.back();
    auto t = double(index) / (count - 1);
    auto mix = [t](PenAxes u, PenAxes v) {
        return PenAxes{std::lerp(u.tilt_x, v.tilt_x, t), std::lerp(u.tilt_y, v.tilt_y, t),
                       u.rotation + t * std::remainder(v.rotation - u.rotation, 360.)};
    };
    auto pose = mix(a, b);
    if (form == Form::Curve && axes.size() > 2) {
        auto c = axes[axes.size() / 2];
        pose = mix(mix(a, c), mix(c, b));
    } else if (form == Form::Cubic && axes.size() > 2) {
        auto c = axes[axes.size() / 3], d = axes[axes.size() * 2 / 3];
        auto mid = mix(c, d);
        pose = mix(mix(mix(a, c), mid), mix(mid, mix(d, b)));
    }
    if (a.time_ns <= b.time_ns) {
        auto duration = b.time_ns - a.time_ns;
        pose.time_ns = a.time_ns + std::uint64_t(double(duration) * t);
    }
    return pose;
}
namespace {
// A DGA span has one control. Preserve a quadratic exactly on the 1/16 px
// grid and reduce a cubic only as far as the grid error permits. The quadratic
// through the endpoints and midpoint differs by D*t*(t-1/2)*(t-1), where D
// is the cubic coefficient. For n equal subintervals the bound is
// |D|/(12*sqrt(3)*n^3). Rounding the three controls costs at most sqrt(2)/32.
bool append_controlled_curve(DocumentData& data, const StrokeOptions& op) {
    const auto& layer = data.layers.at(data.current_layer);
    const auto& plane = *data.active_plane();
    const auto& p = *op.input_path;
    if (op.guide || op.tool != Tool::Figure || !curve_input(op.process.input) || p.size() < 3 ||
        op.process.parameters.close_path || !brush::vector_ink::supported(layer, plane) || layer.common.flags[0] ||
        plane.common.flags[0] || !layer.common.flags[1] || !plane.common.flags[1] || layer.appearance.lock_alpha)
        return false;
    const bool cubic = op.process.input == Form::Cubic;
    auto a = p.front(), b = constrain_line(a, p.back(), op.process.parameters);
    auto c = cubic ? p[p.size() / 3] : p[p.size() / 2];
    auto d = cubic ? p[p.size() * 2 / 3] : c;
    auto local = [&](P v) { return P{v.x - layer.common.x, v.y - layer.common.y}; };
    a = local(a);
    b = local(b);
    c = local(c);
    d = local(d);
    for (auto v : {a, b, c, d})
        if (!(std::abs(v.x) < 8388607 && std::abs(v.y) < 8388607))
            throw std::invalid_argument("brush.target");
    auto at = [&](double t) {
        if (!cubic)
            return between(between(a, c, t), between(c, b, t), t);
        auto inner = between(c, d, t);
        return between(between(between(a, c, t), inner, t), between(inner, between(d, b, t), t), t);
    };
    const auto error = .1 - std::numbers::sqrt2 / 32.;
    const auto coefficient = cubic ? std::hypot(b.x - a.x + 3 * (c.x - d.x), b.y - a.y + 3 * (c.y - d.y)) : 0.;
    auto count = std::max(1, int(std::ceil(std::cbrt(coefficient / (12 * std::sqrt(3.) * error)))));
    brush::VectorStroke result;
    const auto width = vector_path_raw_half_width(layer.common.resolution, op.process.millimeters, op.process.diameter,
                                                  op.physical_width);
    result.geometry.half_width_bits = std::bit_cast<unsigned>(width);
    auto grid = [](double v) {
        if (!(std::abs(v) < 8388607))
            throw std::invalid_argument("brush.target");
        return raw(16 * v);
    };
    for (int i = 0; i < count; ++i) {
        if (op.cancellation.stop_requested())
            throw std::runtime_error("fill.cancelled");
        auto lo = at(double(i) / count), hi = at(double(i + 1) / count), mid = at((i + .5) / count);
        brush::NativeSpan segment{};
        segment.x0 = grid(lo.x);
        segment.y0 = grid(lo.y);
        segment.x1 = grid(hi.x);
        segment.y1 = grid(hi.y);
        // A vanishing chord may still describe a small loop. Let the regular
        // sampled contour handle this case before modifying the native graph.
        if (segment.x0 == segment.x1 && segment.y0 == segment.y1)
            return false;
        segment.control_x = grid(2 * mid.x - .5 * (lo.x + hi.x));
        segment.control_y = grid(2 * mid.y - .5 * (lo.y + hi.y));
        constexpr auto one = std::bit_cast<unsigned>(1.f);
        segment.width = {{0, 0, one}, {0, one, one}};
        if (!i)
            result.keys.push_back({lo.x, lo.y, 1.});
        result.geometry.spans.push_back(std::move(segment));
        result.keys.push_back({hi.x, hi.y, 1.});
    }
    brush::vector_ink::insert(data, result);
    return true;
}
}  // namespace

namespace {
// Native tools consume 1/16-pixel owner coordinates. Keep their truncation,
// editable curve construction, tip profiles and selection clipping intact.
bool native_outline(Document& doc, const StrokeOptions& o, Rect* local_damage) {
    const auto& pts = *o.input_path;
    const auto& c = doc.data.layers.at(doc.data.current_layer).common;
    const auto a = pts.front(), b = pts.back();
    auto checked = [](double x) {
        if (!std::isfinite(x) || x < INT32_MIN || x > INT32_MAX)
            throw std::invalid_argument("drawing_tools.coordinates_outside_the_native_range");
        return int(x);
    };
    auto check = [&](const auto& result) {
        if (!result.error.empty())
            throw std::runtime_error(result.error);
        if (!result.handled || result.cancelled)
            throw std::runtime_error("drawing_tools.operation_unavailable_on_this_plane");
        if (result.performed && local_damage)
            *local_damage = result.dirty;
        return result.performed;
    };
    if (o.tool == Tool::Shape) {
        ShapeToolSettings s;
        s.pen_width_px = o.line.pen_width_px;
        s.pen_width_mm = o.line.pen_width_mm;
        s.pen_color = o.color;
        ShapeToolSession session(doc, s, o.physical_width);
        check(session.update({checked((a.x + b.x - 2. * c.x) * 8), checked((a.y + b.y - 2. * c.y) * 8),
                              checked(std::abs(a.x - b.x) * 8), checked(std::abs(a.y - b.y) * 8), 0},
                             o.cancellation));
        return check(session.finish(o.cancellation));
    }
    if (o.tool == Tool::Polyline) {
        PolylineToolSettings s;
        s.pen_width_px = o.line.pen_width_px;
        s.pen_width_mm = o.line.pen_width_mm;
        s.pen_color = o.color;
        PolylineToolSession session(doc, s, o.physical_width, {false, o.pen.input_platform});
        std::optional<PolylineRawPoint> previous;
        for (auto pt : pts) {
            PolylineRawPoint next{checked((pt.x - c.x) * 16), checked((pt.y - c.y) * 16)};
            if (next != previous) {
                check(session.append_raw_point(next, o.cancellation));
                previous = next;
            }
        }
        return check(session.finish(o.cancellation));
    }
    auto local = [&](P pt) { return LineCurveRawPoint{(pt.x - c.x) * 16, (pt.y - c.y) * 16}; };
    const auto& plane = *doc.data.active_plane();
    const auto ink = plane.common.flags[4] ? plane.common.color : o.color;
    const auto kind = o.tool == Tool::Line ? VectorLineCurveKind::Line : VectorLineCurveKind::Quadratic;
    LineCurveToolSession session(doc, kind, o.line, ink, o.physical_width, o.pen.input_platform);
    check(session.begin_raw(local(a), o.cancellation));
    auto done = check(session.release_endpoint_raw(local(b), o.cancellation));
    if (o.tool == Tool::Curve && session.stage() == LineCurveToolStage::Control)
        done = check(session.commit_control_raw(local(pts[pts.size() / 2]), o.cancellation));
    return done;
}
}  // namespace

namespace {
bool ready_to_draw(const StrokeOptions& o) {
    if (!o.input_path || o.input_path->empty())
        return false;
    const auto& cfg = o.process;
    // A fixed-size shape takes its dimensions from the tool. A tap alone
    // supplies its origin, even if the input coalesced identical samples.
    return o.input_path->size() >= 2 || (outline_pen(o.tool, cfg.output) && fixed_input(cfg.input) &&
                                         cfg.parameters.aspect && cfg.parameters.aspect_mode == 1);
}
}  // namespace
bool draw_paths_on_plane(Document& doc, const StrokeOptions& o, Rect* local_damage) {
    if (local_damage)
        *local_damage = {};
    if (!ready_to_draw(o))
        return false;
    if (o.tool == Tool::Line || o.tool == Tool::Curve || o.tool == Tool::Polyline || o.tool == Tool::Shape) {
        const auto* target = doc.data.active_plane();
        if (!target)
            throw std::invalid_argument("drawing_tools.operation_unavailable_on_this_plane");
        if (!target->raster)
            return native_outline(doc, o, local_damage);
        const auto& owner = doc.data.layers.at(doc.data.current_layer);
        const auto pitch = line_bitmap_scale(owner, *target);
        // LINE and CURV can generate an 8x binary contour directly. SHAP
        // and PLLN require a normal colour surface. Other writable rasters
        // use the same path and selected brush coverage as STAR figures.
        const bool detail =
            (o.tool == Tool::Line || o.tool == Tool::Curve) && pitch == 8 &&
            owner.common.resolution == doc.data.base.dpi &&
            (!doc.region_selection.active() || doc.region_selection.state == SelectionLayerState::FullPlane ||
             selection_carrier_dpi(doc.region_selection, doc.data.base.dpi) == doc.data.base.dpi);
        if (detail || (!target->ink && can_apply_shape_outline(doc.data)))
            return native_outline(doc, o, local_damage);
        if (!pitch && !target->raster->can_edit())
            throw std::invalid_argument("drawing_tools.operation_unavailable_on_this_plane");
        auto edit = o;
        edit.tool = Tool::Figure;
        edit.process = ProcessSettings::from(*recipe("studio/figures/line"));
        edit.process.input = native_output(o.tool)->input;
        const auto width =
            o.physical_width ? o.line.pen_width_mm * owner.common.resolution / 25.4 : double(o.line.pen_width_px);
        if (!std::isfinite(width) || width < 0)
            throw std::invalid_argument("brush.invalid");
        edit.process.diameter = int(std::clamp(std::round(width), 1., double(INT_MAX)));
        edit.process.millimeters = o.line.pen_width_mm;
        return draw_paths_on_plane(doc, edit, local_damage);
    }
    Document temp(doc.data);
    temp.region_selection = doc.region_selection;
    temp.set_history_limit(1);
    const auto& plane = *doc.data.active_plane();
    const auto& origin = doc.data.layers.at(doc.data.current_layer).common;
    const auto& cfg = o.process;
    const auto& param = cfg.parameters;
    const bool balloon = cfg.output == Output::Balloon;
    const bool frame = cfg.output == Output::Frame;
    const bool figure =
        balloon ||
        (o.tool == Tool::Figure && (fixed_input(cfg.input) || cfg.input == Form::Polyline || cfg.input == Form::Cubic));
    const bool inside = plane.raster && figure && param.draw_mode != 1;
    // Vector owners store editable outlines and derive ink from the plane.
    // They don't accept a second raster in the same plane.
    const bool border = frame ? param.frame_border : (!plane.raster || !figure || param.draw_mode != 0);
    const bool pair = (figure && param.draw_mode == 2) || cfg.output == Output::Focus;
    auto ink = [&](int source, const ToolColor& custom) {
        return !pair || !source ? o.color : source == 1 ? o.secondary_color : custom.rgba();
    };
    const auto opacity = balloon ? unsigned(param.balloon_opacity) : cfg.opacity;
    auto extend_damage = [&](Rect r) {
        if (!local_damage || r.width <= 0 || r.height <= 0)
            return;
        auto& box = *local_damage;
        if (!box.width || !box.height)
            box = r;
        else {
            const int x = std::min(r.x, box.x), y = std::min(r.y, box.y);
            box = {x, y, std::max(r.x + r.width, box.x + box.width) - x,
                   std::max(r.y + r.height, box.y + box.height) - y};
        }
    };
    PolylineToolSettings settings;
    settings.pen_color = plane.common.flags[4] ? plane.common.color : ink(param.line_source, param.line_color);
    settings.pen_width_px = o.process.diameter;
    settings.pen_width_mm = o.process.millimeters;
    bool changed =
        !cfg.outline && !plane.raster && !doc.region_selection.active() && append_controlled_curve(temp.data, o);
    if (!changed) {
        EffectLayout layout;
        if (o.tool == Tool::Effects && !curve_input(cfg.input))
            layout = effect_lines(*o.input_path, cfg, 0, inner_frame(doc.data.base));
        else
            layout.lines = construct_paths(*o.input_path, cfg, 0, inner_frame(doc.data.base));
        if (!layout.center.empty() && plane.raster) {
            auto fill = o;
            fill.guide.reset();
            fill.tool = Tool::FillRegion;
            fill.process.output = Output::Fill;
            fill.process.input = Form::Lasso;
            fill.process.area = AreaRule::Direct;
            fill.process.opacity = unsigned(param.focus_opacity);
            fill.color = ink(param.fill_source, param.fill_color);
            fill.input_path = std::make_shared<const ToolPath>(std::move(layout.center));
            Rect bounds{};
            if (apply_region(temp, fill, &bounds)) {
                changed = true;
                extend_damage(bounds);
            }
        }
        auto& paths = layout.lines;
        if (o.guide && o.guide->kind == Output::Symmetry && o.guide->enabled) {
            const auto copies = std::clamp(o.guide->divisions, 1u, 32u);
            std::size_t remaining = (8u << 20) / copies;
            for (const auto& path : paths) {
                if (path.size() > remaining)
                    throw std::length_error("pointEntry.tooLong");
                remaining -= path.size();
            }
            const auto count = paths.size();
            for (unsigned i = 1; i < copies; ++i)
                for (std::size_t j = 0; j < count; ++j) {
                    auto arm = paths[j];
                    for (auto& pt : arm)
                        pt = o.guide->copy(pt, i);
                    paths.push_back(std::move(arm));
                }
        }
        std::size_t stroke_index = 0;
        for (const auto& path : paths) {
            const auto scale = layout.widths.empty() ? 1. : layout.widths[(stroke_index++) % layout.widths.size()];
            settings.pen_width_mm = cfg.millimeters * scale;
            settings.pen_width_px = int(std::clamp(std::round(cfg.diameter * scale), 1., double(INT_MAX)));
            if (path.size() < 2)
                continue;
            if (o.cancellation.stop_requested())
                throw std::runtime_error("fill.cancelled");
            if (inside && path.size() >= 3) {
                auto fill = o;
                fill.tool = Tool::FillRegion;
                fill.guide.reset();
                fill.process.input = Form::Lasso;
                fill.process.area = AreaRule::Direct;
                fill.process.output = Output::Fill;
                fill.process.opacity = opacity;
                fill.color = ink(param.fill_source, param.fill_color);
                fill.input_path = std::make_shared<const ToolPath>(path);
                Rect bounds{};
                if (apply_region(temp, fill, &bounds)) {
                    changed = true;
                    extend_damage(bounds);
                }
            }
            if (!border)
                continue;
            if (plane.raster || cfg.outline) {
                auto style = std::make_shared<brush::Style>(outline_setting(cfg));
                // Drag stabilization belongs to freehand input. Applying it
                // to generated vertices bends straight edges and corners.
                if (cfg.input != Form::Brush)
                    style->stabilization = 0;
                if (o.tool == Tool::Effects)
                    style->size = std::clamp(style->size * scale, .1, 65535.);
                if (!(settings.pen_color >> 48))
                    style->blend = brush::Composite::Erase;
                const auto c = settings.pen_color;
                brush::Stroke line;
                line.name = "@studioTools.figures";
                line.style = style;
                line.color = {std::uint16_t(c), std::uint16_t(c >> 16), std::uint16_t(c >> 32), std::uint16_t(c >> 48)};
                if (style->blend == brush::Composite::Erase)
                    line.color.a = 65535;
                line.secondary = {std::uint16_t(o.secondary_color), std::uint16_t(o.secondary_color >> 16),
                                  std::uint16_t(o.secondary_color >> 32), std::uint16_t(o.secondary_color >> 48)};
                line.diameter = style->pixels(origin.resolution, o.view_scale);
                line.input_zoom = o.view_scale;
                line.device = o.tablet  ? brush::ContactSource::Tablet
                              : o.touch ? brush::ContactSource::Touch
                                        : brush::ContactSource::Pointer;
                brush::Contact ink(temp, std::move(line));
                for (std::size_t i = 0; i + 1 < path.size(); ++i) {
                    if (!(i % 2048) && o.cancellation.stop_requested())
                        throw std::runtime_error("fill.cancelled");
                    ink.append({path[i].x, path[i].y, path[i].pressure});
                }
                if (ink.finish({path.back().x, path.back().y, path.back().pressure}, "@studioTools.figures")) {
                    changed = true;
                    if (local_damage) {
                        Rect r = ink.damage();
                        r.x -= origin.x;
                        r.y -= origin.y;
                        extend_damage(r);
                    }
                }
                continue;
            }
            PolylineToolSession s(temp, settings, o.physical_width, {false, o.pen.input_platform});
            std::optional<PolylineRawPoint> previous;
            for (auto q : path) {
                PolylineRawPoint v{raw(16 * (q.x - origin.x)), raw(16 * (q.y - origin.y))};
                if (previous == v)
                    continue;
                auto status = s.append_raw_point(v);
                if (!status.error.empty())
                    throw std::runtime_error(status.error);
                previous = v;
            }
            auto result = s.finish(o.cancellation);
            if (!result.error.empty())
                throw std::runtime_error(result.error);
            if (result.cancelled)
                throw std::runtime_error("fill.cancelled");
            changed |= result.performed;
        }
    }
    if (!changed)
        return false;
    if (o.cancellation.stop_requested())
        throw std::runtime_error("fill.cancelled");
    if (!plane.raster)
        brush::synchronize_vectors(temp.data);
    doc.transact(
        "@studioTools.figures", [&](DocumentData& d) { d = std::move(temp.data); }, HistorySelection::PreserveCurrent);
    return true;
}

bool apply_paths(Document& doc, const StrokeOptions& op, Rect* damage) {
    if (damage)
        *damage = {};
    if (!ready_to_draw(op))
        return false;
    if (op.tool == Tool::Comic || op.tool == Tool::Effects)
        return apply_panel_paths(doc, op);
    return draw_paths_on_plane(doc, op, damage);
}
std::optional<brush::NativeStroke> reshape_line(std::span<const brush::NativeStroke> lines, const StrokeOptions& o,
                                                double origin_x, double origin_y) {
    if (lines.empty() || !o.input_path || o.input_path->size() < 2)
        return {};
    auto points = *o.input_path;
    const auto& cfg = o.process.parameters;
    if (o.process.output == Output::Redraw && cfg.simplify && points.size() > 2) {
        auto working = points;
        for (int pass = 0; pass < std::clamp((cfg.redraw_level + 4) / 5, 1, 20); ++pass) {
            for (std::size_t i = 1; i + 1 < points.size(); ++i)
                working[i] = between(points[i], between(points[i - 1], points[i + 1], .5), .5);
            points.swap(working);
        }
    }
    std::vector<double> length;
    length.reserve(points.size());
    double total = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        auto& p = points[i];
        p.x = 16 * (p.x - origin_x);
        p.y = 16 * (p.y - origin_y);
        if (i)
            total += distance(points[i - 1], p);
        length.push_back(total);
    }
    auto hit = brush::nearest_span(lines, {points.front().x, points.front().y});
    if (!hit || total == 0)
        return {};
    auto changed = lines[hit->stroke];
    auto& first = changed.spans.at(hit->span);
    auto anchor = brush::point_on_span(first, hit->parameter);
    const double reach = 8. * o.process.diameter + std::bit_cast<float>(changed.half_width_bits);
    if (std::hypot(anchor.x - points.front().x, anchor.y - points.front().y) > reach)
        return {};
    auto end = brush::nearest_span(std::span(&changed, 1), {points.back().x, points.back().y});
    if (!end)
        return {};
    auto lo = std::min(hit->span, end->span), hi = std::max(hit->span, end->span);
    const bool backwards = hit->span > end->span || (hit->span == end->span && hit->parameter > end->parameter);
    auto input = [&](double t) {
        auto s = std::clamp(backwards ? 1. - t : t, 0., 1.) * total;
        auto it = std::lower_bound(length.begin(), length.end(), s);
        if (it == length.begin())
            return points.front();
        if (it == length.end())
            return points.back();
        auto i = std::size_t(it - length.begin());
        return between(points[i - 1], points[i], (s - length[i - 1]) / (length[i] - length[i - 1]));
    };
    if (o.process.output == Output::RedrawWidth) {
        const float base = std::bit_cast<float>(changed.half_width_bits);
        if (!(base > 0))
            return {};
        const bool uniform = !o.process.pressure && lo == 0 && hi + 1 == changed.spans.size() &&
                             std::ranges::all_of(changed.spans, [](const auto& span) { return span.fixed_width; });
        if (uniform) {
            changed.half_width_bits = std::bit_cast<unsigned>(float(8. * o.process.diameter));
            return changed;
        }
        // A constant-width source can receive a pressure contour. Allocate
        // local width knots without changing the line's uniform base width.
        std::set<int> variable;
        for (auto j = lo; j <= hi; ++j)
            if (changed.spans[j].fixed_width)
                variable.insert(changed.spans[j].model);
        for (std::size_t i = 0; i < changed.spans.size(); ++i) {
            auto& part = changed.spans[i];
            if (!variable.contains(part.model))
                continue;
            part.fixed_width = false;
            part.width = {{-1, 0, std::bit_cast<unsigned>(1.f)},
                          {-1, std::bit_cast<unsigned>(1.f), std::bit_cast<unsigned>(1.f)}};
        }
        for (std::size_t i = lo; i <= hi; ++i) {
            auto& span = changed.spans[i];
            if (span.width.size() < 2 || o.process.pressure) {
                span.width.clear();
                const auto count = std::clamp<std::size_t>(1 + points.size() / (hi + 1 - lo), 2, 32);
                for (std::size_t n = 0; n <= count; ++n)
                    span.width.push_back({-1, std::bit_cast<unsigned>(float(n) / count), 0});
            }
            for (auto& key : span.width) {
                auto pos = std::bit_cast<float>(key.parameter_bits);
                auto p = input((double(i - lo) + pos) / (hi + 1 - lo));
                const auto pressure = o.process.pressure ? std::clamp(p.pressure, 0., 1.) : 1.;
                auto value = float(o.process.diameter * 8. * pressure / base);
                key.scale_bits = std::bit_cast<unsigned>(value);
            }
        }
    } else {
        for (std::size_t i = lo; i <= hi; ++i) {
            auto& seg = changed.spans[i];
            auto a = input(double(i - lo) / (hi - lo + 1)), b = input(double(i + 1 - lo) / (hi - lo + 1));
            auto center = input((i - lo + .5) / (hi - lo + 1));
            if (i != lo || (!i && (cfg.redraw_ends == 2 || (cfg.redraw_ends == 1 && !backwards)))) {
                seg.x0 = raw(a.x);
                seg.y0 = raw(a.y);
            }
            if (i != hi ||
                (hi + 1 == changed.spans.size() && (cfg.redraw_ends == 2 || (cfg.redraw_ends == 1 && backwards)))) {
                seg.x1 = raw(b.x);
                seg.y1 = raw(b.y);
            }
            seg.control_x = raw(2 * center.x - (double(seg.x0) + seg.x1) * .5);
            seg.control_y = raw(2 * center.y - (double(seg.y0) + seg.y1) * .5);
            seg.linear = false;
        }
    }
    return changed;
}
}  // namespace retas::studio
