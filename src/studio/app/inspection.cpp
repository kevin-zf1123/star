#include "../../tools/vector/point_edit.hpp"
#include "app.hpp"
#include "vector_target.hpp"
#include "../../tools/vector/drawing_index.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <limits>

namespace retas::studio {
namespace {
float value(std::uint32_t bits) {
    return std::bit_cast<float>(bits);
}
std::string number(double v) {
    char text[48];
    std::snprintf(text, sizeof text, "%.7g", v);
    return text;
}
std::string word(std::uint32_t bits) {
    char text[16];
    std::snprintf(text, sizeof text, "%08X", unsigned(bits));
    return text;
}
constexpr auto blue = ui::Color::rgb(0x2877df);
constexpr auto orange = ui::Color::rgb(0xe8731b);
constexpr auto purple = ui::Color::rgb(0x933cdc);
constexpr auto white = ui::Color::rgb(0xffffff);

// Keep the dot pattern anchored to the endpoint through partial redraws.
// Clip before iterating, since a control can be far outside the document.
void guide(ui::Painter& p, ui::Point a, ui::Point b) {
    const auto clip = p.clip().inset(-1);
    const double dx = double(b.x) - a.x, dy = double(b.y) - a.y;
    const double length = std::hypot(dx, dy);
    if (!length || !std::isfinite(length))
        return;
    double start = 0, end = 1;
    auto restrict_to = [&](double origin, double delta, double left, double width) {
        if (!delta)
            return origin >= left && origin <= left + width;
        double x = (left - origin) / delta, y = (left + width - origin) / delta;
        start = std::max(start, std::min(x, y));
        end = std::min(end, std::max(x, y));
        return start <= end;
    };
    if (!restrict_to(a.x, dx, clip.x, clip.w) || !restrict_to(a.y, dy, clip.y, clip.h))
        return;
    constexpr double spacing = 5;
    for (double d = std::ceil(start * length / spacing) * spacing; d < end * length; d += spacing) {
        const double t = d / length;
        p.box({float(a.x + t * dx) - 1, float(a.y + t * dy) - 1, 2, 2}, orange, 1);
    }
}

void markers(ui::Painter& p, const brush::NativeSpan& s, std::size_t width_index, auto screen) {
    const auto first = screen(s.x0, s.y0), last = screen(s.x1, s.y1);
    if (!s.linear) {
        const auto c = screen(s.control_x, s.control_y);
        guide(p, first, c);
        guide(p, last, c);
        p.box({c.x - 5, c.y - 5, 10, 10}, orange, 2, white, 1.5f);
    }
    for (auto v : {first, last})
        p.box({v.x - 5, v.y - 5, 10, 10}, white, 5, blue, 2.5f);
    if (!s.fixed_width && width_index < s.width.size()) {
        const float t = value(s.width[width_index].parameter_bits);
        if (t >= 0 && t <= 1) {
            const auto point = brush::point_on_span(s, t);
            const auto v = screen(point.x, point.y);
            p.box({v.x - 8, v.y - 8, 16, 16}, {0, 0, 0, 0}, 8, purple, 2);
        }
    }
}

// Fit the centerline and its control polygon into the panel independently
// from page zoom. The miniature never becomes a drawing or export surface.
void detail(ui::Painter& p, ui::Rect bounds, const Inspection& v, ui::Palette colors) {
    const auto& s = *v.segment();
    p.box(bounds, colors.background, 7, colors.edge, 1);
    auto range = [](int a, int c, int b) { return std::minmax({double(a), double(c), double(b)}); };
    const auto [l, r] = range(s.x0, s.linear ? s.x0 : s.control_x, s.x1);
    const auto [t, b] = range(s.y0, s.linear ? s.y0 : s.control_y, s.y1);
    const auto area = bounds.inset(14);
    const double scale = std::min(area.w / std::max(r - l, 1.), area.h / std::max(b - t, 1.));
    auto screen = [&](double x, double y) {
        return ui::Point{float(area.x + area.w / 2 + (x - (l + r) / 2) * scale),
                         float(area.y + area.h / 2 + (y - (t + b) / 2) * scale)};
    };
    // A quadratic's speed is bounded by twice its longest control edge.
    // Sample the fitted widget in points, independent of document size.
    const int steps = std::max(1, int(std::ceil(2 * std::hypot(area.w, area.h))));
    for (int i = 0; i <= steps; ++i) {
        auto q = brush::point_on_span(s, double(i) / steps);
        auto at = screen(q.x, q.y);
        p.box({at.x - 1, at.y - 1, 2, 2}, colors.ink, 1);
    }
    markers(p, s, v.width, screen);
}
}  // namespace

const brush::NativeSpan* Inspection::segment() const {
    if (stroke >= lines.size() || span >= lines[stroke].spans.size())
        return nullptr;
    return &lines[stroke].spans[span];
}

Output App::point_operation() const {
    const auto* tool = keys.slot(keys.current(options.tool));
    if (tool && tool->target() == Tool::Inspect)
        return tool->options.process.output;
    if (tool && tool->target() == Tool::Object && tool->options.process.parameters.object_vector == 3)
        return Output::PointWidth;
    return Output::PointMove;
}
bool App::pick_vector_owner(Tool tool, ui::Point doc, float scale, const Subtool& source) {
    if (!project.editable() || mode == Mode::PaintMan || !std::isfinite(scale) || scale <= 0)
        return false;
    const auto& d = project.active().document->data;
    if (!d.dga)
        return false;
    // Grips already displayed by the inspector win over a curve passing
    // underneath them, including Bezier handles away from the centreline.
    if (tool == Tool::Inspect && inspection_editable() && source.options.process.output == Output::PointMove) {
        const auto& s = *inspection->segment();
        const auto& l = d.layers.at(d.current_layer).common;
        auto near = [&](int x, int y) {
            return scale * std::hypot(doc.x - l.x - x / 16., doc.y - l.y - y / 16.) <= ui::TapOptions{}.travel;
        };
        if (near(s.x0, s.y0) || near(s.x1, s.y1) || (!s.linear && near(s.control_x, s.control_y)))
            return true;
    }
    double radius = ui::TapOptions{}.travel / scale;
    if (tool == Tool::Redraw)
        radius = process_for(tool).diameter * .5;
    if (tool == Tool::Push) {
        auto& push = source.options.push;
        radius =
            (keys.size_unit(tool, contact_subtool).value_or(options.physical_width) ? push.area_mm * owner_dpi() / 25.4
                                                                                    : push.area_px) /
            (push.sync_view_scale ? scale : 1.);
    }
    std::optional<std::pair<std::size_t, std::size_t>> chosen;
    auto best = radius * 16.;
    for (std::size_t i = d.layers.size(); i-- > 0;) {
        const auto& l = d.layers[i];
        if (!std::ranges::any_of(l.planes, [&](const auto& plane) { return eligible_vector(l, plane); }))
            continue;
        const VectorPoint p{(doc.x - l.common.x) * 16., (doc.y - l.common.y) * 16.};
        if (l.appearance.mask && l.appearance.mask_enabled &&
            !l.appearance.coverage(int(std::floor(p.x / 16)), int(std::floor(p.y / 16))))
            continue;
        for (std::size_t j = l.planes.size(); j-- > 0;) {
            if (!eligible_vector(l, l.planes[j]))
                continue;
            auto index = i == std::size_t(d.current_layer) ? strokes.spatial(project) : nullptr;
            auto lines = index ? index->nearest(*project.active().document, p, j) : brush::drawing_strokes(l, j);
            auto hit = brush::nearest_span(lines, p);
            if (!hit)
                continue;
            const auto& line = lines[hit->stroke];
            const auto at = brush::point_on_span(line.spans[hit->span], hit->parameter);
            const auto gap = std::max(0., std::hypot(p.x - at.x, p.y - at.y) - value(line.half_width_bits));
            if (gap < best || (!chosen && gap == best)) {
                chosen = {{i, j}};
                best = gap;
            }
            if (best == 0 && chosen)
                break;
        }
        if (best == 0 && chosen)
            break;
    }
    if (!chosen)
        return false;
    auto [i, j] = *chosen;
    if (i != std::size_t(d.current_layer) || j != std::size_t(d.layers[i].current_plane)) {
        project.select_plane(i, j);
        inspection.reset();
        rebuild = true;
    }
    return supports_output(tool);
}
void App::sync_inspection(bool temporary) {
    const bool shown = temporary || (inspection && (inspection->drag || keys.target(options.tool) == Tool::Object)) ||
                       keys.target(options.tool) == Tool::Inspect;
    if (playing || !shown || !supports_output(Tool::Inspect)) {
        inspection.reset();
        return;
    }
    const auto& d = project.active().document->data;
    const auto& owner = d.layers.at(d.current_layer);
    const auto layer = owner.common.runtime_identity, plane = d.active_plane()->common.runtime_identity;
    const auto key = project.key(project.active_id());
    if (inspection && inspection->drawing == key && inspection->layer == layer && inspection->plane == plane)
        return;
    std::optional<int> preserve;
    std::size_t segment = 0, node = 0;
    if (inspection && inspection->plane == plane && inspection->layer == layer && inspection->segment()) {
        preserve = inspection->lines[inspection->stroke].line;
        segment = inspection->span;
        node = inspection->width;
    }
    auto& view = inspection.emplace();
    view.drawing = key;
    view.layer = layer;
    view.plane = plane;
    try {
        view.lines = brush::drawing_strokes(owner, std::size_t(owner.current_plane));
        if (preserve) {
            auto found = std::ranges::find(view.lines, *preserve, &brush::NativeStroke::line);
            if (found != view.lines.end() && !found->spans.empty()) {
                view.stroke = std::size_t(found - view.lines.begin());
                view.span = std::min(segment, found->spans.size() - 1);
                if (auto& width = found->spans[view.span].width; !width.empty())
                    view.width = std::min(node, width.size() - 1);
            }
        }
    } catch (const std::exception& e) {
        view.error = tr(e.what());
        message(view.error);
    }
}

bool App::inspection_editable() const {
    if (!inspection || !inspection->segment() || !project.editable() || !project.current(inspection->drawing))
        return false;
    const auto& data = project.active().document->data;
    const auto* plane = data.active_plane();
    if (!plane || inspection->layer != data.layers.at(data.current_layer).common.runtime_identity ||
        inspection->plane != plane->common.runtime_identity)
        return false;
    const auto& layer = data.layers.at(data.current_layer);
    return layer.common.flags[1] && !layer.common.flags[0] && layer.appearance.visible() &&
           !layer.appearance.lock_alpha && !plane->common.flags[0] && plane->common.flags[1] && !layer.opaque &&
           !plane->opaque && !plane->raster && supports_output(Tool::Inspect);
}
void App::edit_inspection(brush::NativeStroke changed, std::string label, std::string preset, PointEdit point) {
    if (!inspection_editable() || gesture)
        return;
    auto op = options;
    op.tool = Tool::Inspect;
    op.point = point;
    op.secondary_color = pack_ink(ink_colors[1 - ink_index]);
    op.edited_line = std::make_shared<const brush::NativeStroke>(std::move(changed));
    if (!preset.empty()) {
        auto* slot = keys.slot(preset);
        if (!slot || slot->tool != Tool::Ink || !slot->options.ink_style)
            return;
        keys.project(preset, op);
        op.replace_material = true;
    }
    queue_filter(std::move(op), std::move(label));
}
void App::adjust_inspection_width(bool node, double amount) {
    if (!inspection_editable())
        return;
    auto& v = *inspection;
    auto edited = v.lines.at(v.stroke);
    const auto base = value(edited.half_width_bits) / 8.;
    if (node) {
        auto& span = edited.spans.at(v.span);
        auto& key = span.width.at(v.width);
        if (!(base > 0))
            return;
        key.scale_bits = std::bit_cast<unsigned>(float(std::max(0., value(key.scale_bits) + amount / base)));
        // A width key at a shared endpoint has a mate on the next curve.
        auto t = value(key.parameter_bits);
        if (t == 0 || t == 1) {
            int vertex = t == 0 ? span.vertex_a : span.vertex_b;
            for (auto& s : edited.spans)
                if (!s.width.empty()) {
                    if (s.vertex_a == vertex)
                        s.width.front().scale_bits = key.scale_bits;
                    if (s.vertex_b == vertex)
                        s.width.back().scale_bits = key.scale_bits;
                }
        }
    } else {
        if (base + amount <= 0)
            return;
        edited.half_width_bits = std::bit_cast<unsigned>(float(8 * (base + amount)));
    }
    edit_inspection(std::move(edited), tr("inspection.edit_width"));
}
void App::inspect_pointer(ui::Input type, ContinuousViewPoint at, float scale) {
    using H = Inspection::Handle;
    if (type == ui::Input::Down) {
        sync_inspection(true);
        if (!inspection)
            return;
        const auto& data = project.active().document->data;
        const auto& layer = data.layers.at(data.current_layer);
        auto action = point_operation();
        if (auto* held = keys.slot(contact_subtool); held && held->target() == Tool::Inspect)
            action = held->options.process.output;
        if (action != Output::PointMove && action != Output::None) {
            auto& view = *inspection;
            const auto p = VectorPoint{16 * (at.x - layer.common.x), 16 * (at.y - layer.common.y)};
            auto hit = brush::nearest_span(view.lines, p);
            if (!hit) {
                message(tr("pointTool.near"));
                return;
            }
            const auto& line = view.lines[hit->stroke];
            const auto& span = line.spans[hit->span];
            const double d0 = std::hypot(span.x0 - p.x, span.y0 - p.y) * scale / 16.;
            const double d1 = std::hypot(span.x1 - p.x, span.y1 - p.y) * scale / 16.;
            const auto centre = brush::point_on_span(span, hit->parameter);
            const double distance =
                (std::hypot(centre.x - p.x, centre.y - p.y) - value(line.half_width_bits)) * scale / 16.;
            if (distance > ui::TapOptions{}.travel) {
                message(tr("pointTool.near"));
                return;
            }
            view.stroke = hit->stroke;
            view.span = hit->span;
            view.width = 0;
            rebuild = true;
            if (!inspection_editable()) {
                message(tr("inspection.control_points_read_only"));
                return;
            }
            double t = hit->parameter;
            const bool left = d0 <= d1;
            view.width = left || span.width.empty() ? 0 : span.width.size() - 1;
            const bool near = std::min(d0, d1) <= ui::TapOptions{}.travel;
            if (action == Output::PointAdd && near) {
                // An add gesture starting on a node can drag it instead.
                view.drag.emplace(Inspection::Drag{left ? H::Start : H::End, at, line});
                helper_drag = true;
                return;
            }
            if (action != Output::PointAdd && action != Output::PointSplit && !near) {
                message(tr("pointTool.vertex"));
                return;
            }
            if (near)
                t = left ? 0. : 1.;
            double initial = 0;
            if (action == Output::PointWidth) {
                initial = value(line.half_width_bits) / 8.;
                if (!span.fixed_width && !span.width.empty())
                    initial *= value((left ? span.width.front() : span.width.back()).scale_bits);
            }
            if (action == Output::PointOpacity)
                initial = point_opacity(*data.active_plane(), line.line, left ? span.vertex_a : span.vertex_b);
            view.drag.emplace(Inspection::Drag{H::Action, at, line, {action, span.subcurve, t, initial}, initial});
            helper_drag = true;
            return;
        }
        auto handle = [&]() -> std::optional<H> {
            if (!inspection_editable())
                return {};
            auto& s = *inspection->segment();
            std::optional<H> result;
            double best = ui::TapOptions{}.travel;
            auto try_point = [&](H id, int x, int y) {
                auto dist = scale * std::hypot(at.x - layer.common.x - x / 16., at.y - layer.common.y - y / 16.);
                if (dist <= best) {
                    result = id;
                    best = dist;
                }
            };
            try_point(H::Start, s.x0, s.y0);
            try_point(H::End, s.x1, s.y1);
            if (!s.linear)
                try_point(H::Control, s.control_x, s.control_y);
            else if (!result)
                try_point(H::Control, int((std::int64_t(s.x0) + s.x1) / 2), int((std::int64_t(s.y0) + s.y1) / 2));
            return result;
        };
        auto picked = handle();
        if (!picked) {
            inspect_at(at);
            if (!inspection_editable())
                return;
            picked = handle();
            if (!picked) {
                auto& span = *inspection->segment();
                auto position = VectorPoint{16 * (at.x - layer.common.x), 16 * (at.y - layer.common.y)};
                auto& selected = inspection->lines.at(inspection->stroke);
                auto hit = brush::nearest_span(std::span{&selected, 1}, position);
                if (!hit)
                    return;
                auto pt = brush::point_on_span(span, hit->parameter);
                if ((std::hypot(position.x - pt.x, position.y - pt.y) - value(selected.half_width_bits)) * scale / 16 >
                    ui::TapOptions{}.travel)
                    return;
                picked = H::Translate;
            }
        }
        auto& view = *inspection;
        // Selecting a handle on the current span bypasses inspect_at().
        // The width control must follow the endpoint even in that case.
        if (*picked == H::Start)
            view.width = 0;
        if (*picked == H::End) {
            const auto& keys = view.segment()->width;
            view.width = keys.empty() ? 0 : keys.size() - 1;
        }
        view.drag.emplace(Inspection::Drag{*picked, at, view.lines.at(view.stroke)});
        helper_drag = true;
        return;
    }
    if (!inspection || !inspection->drag)
        return;
    if (!inspection_editable()) {
        cancel();
        return;
    }
    auto& v = *inspection;
    auto& drag = *v.drag;
    auto& line = v.lines.at(v.stroke);
    const auto* entry = keys.slot(contact_subtool);
    auto axis = entry && entry->target() == Tool::Inspect ? entry->options.process.input : Form::Point;
    if (drag.handle == H::Action) {
        auto& change = drag.change;
        const auto transform = transform_view();
        const auto start = transform.map(drag.down), now = transform.map(at);
        const auto travel = axis == Form::Vertical ? start.y - now.y : now.x - start.x;
        const bool adjust = change.operation == Output::PointOpacity || change.operation == Output::PointWidth;
        if (adjust) {
            change.value = change.operation == Output::PointOpacity
                               ? std::clamp(drag.initial + .01 * travel, 0., 1.)
                               : std::clamp(drag.initial + .1 * travel, .01, 4096.);
            scene().invalidate(Canvas);
        }
        if (type == ui::Input::Up) {
            auto request = change;
            auto start = transform.map(drag.down), end = transform.map(at);
            const bool apply = adjust ? change.value != drag.initial
                                      : std::hypot(start.x - end.x, start.y - end.y) <= ui::TapOptions{}.travel;
            v.drag.reset();
            helper_drag = false;
            rebuild = true;
            if (apply) {
                // Converting a fixed-width stroke creates an endpoint pair.
                // Remember the new end only after the user has finished dragging.
                if (request.operation == Output::PointWidth && request.parameter == 1 && v.segment()->fixed_width &&
                    v.segment()->width.empty())
                    v.width = 1;
                auto desc = std::ranges::find(recipes(), request.operation, &ToolRecipe::output);
                if (desc != recipes().end())
                    edit_inspection(line, display_title(desc->title), {}, request);
            }
        }
        return;
    }
    auto* active = keys.slot(contact_subtool.empty() ? keys.current(options.tool) : std::string_view(contact_subtool));
    if (active && active->options.process.parameters.object_snap) {
        auto g = guides.find(project.active_id());
        if (g != guides.end() && g->second.enabled && ruler_visible(g->second)) {
            auto q = g->second.project({at.x, at.y}, {drag.down.x, drag.down.y});
            at = {q.x, q.y};
        }
    }
    if (axis == Form::Vertical)
        at.x = drag.down.x;
    if (axis == Form::Horizontal)
        at.y = drag.down.y;
    auto dx = std::round((at.x - drag.down.x) * 16), dy = std::round((at.y - drag.down.y) * 16);
    auto move = [&](int& x, int& y) {
        x = int(std::clamp(x + dx, double(INT32_MIN), double(INT32_MAX)));
        y = int(std::clamp(y + dy, double(INT32_MIN), double(INT32_MAX)));
    };
    line = drag.original;
    auto& span = line.spans.at(v.span);
    if (drag.handle == H::Control) {
        if (span.linear && (dx || dy)) {
            span.control_x = int((std::int64_t(span.x0) + span.x1) / 2);
            span.control_y = int((std::int64_t(span.y0) + span.y1) / 2);
            span.linear = false;
        }
        move(span.control_x, span.control_y);
    } else {
        auto id = drag.handle == H::Start ? span.vertex_a : span.vertex_b;
        for (auto& s : line.spans) {
            bool all = drag.handle == H::Translate;
            if (all || s.vertex_a == id)
                move(s.x0, s.y0);
            if (all || s.vertex_b == id)
                move(s.x1, s.y1);
            if (all)
                move(s.control_x, s.control_y);
        }
    }
    scene().invalidate(Canvas);
    if (type == ui::Input::Up) {
        auto changed = std::move(line);
        line = std::move(drag.original);
        v.drag.reset();
        helper_drag = false;
        if (changed != line)
            edit_inspection(std::move(changed), tr("inspection.edit_geometry"));
        rebuild = true;
    }
}
void App::inspect_at(ContinuousViewPoint pointer) {
    sync_inspection(true);
    if (!inspection)
        return;
    auto& view = *inspection;
    const auto& d = project.active().document->data;
    const auto& owner = d.layers.at(d.current_layer).common;
    auto hit = brush::nearest_span(view.lines, {(pointer.x - owner.x) * 16, (pointer.y - owner.y) * 16});
    if (!hit) {
        message(view.error.empty() ? tr("inspection.no_segments_to_inspect_on_this_plane") : view.error);
        return;
    }
    view.stroke = hit->stroke;
    view.span = hit->span;
    view.width = 0;
    const auto& keys = view.segment()->width;
    double distance = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const double diff = std::abs(value(keys[i].parameter_bits) - hit->parameter);
        if (diff < distance) {
            distance = diff;
            view.width = i;
        }
    }

    rebuild = true;
    message(tr("inspection.line") + std::to_string(view.lines[view.stroke].line) + tr("inspection.segment") +
            std::to_string(view.segment()->subcurve) + tr("inspection.nearest_t") + number(hit->parameter));
}

void App::paint_inspection(ui::Painter& painter, float scale) {
    if (!inspection || !inspection->segment() || inspection->drawing != project.key(project.active_id()))
        return;
    const auto& d = project.active().document->data;
    const auto& origin = d.layers.at(d.current_layer).common;
    if (origin.runtime_identity != inspection->layer || !d.active_plane() ||
        d.active_plane()->common.runtime_identity != inspection->plane)
        return;
    auto p = painter.clipped(paper_transform.bounds(paper));
    if (p.clip().empty())
        return;
    const auto& s = *inspection->segment();
    auto screen = [&](double x, double y) {
        return paper_transform.map(
            {float(paper.x + (origin.x + x / 16) * scale), float(paper.y + (origin.y + y / 16) * scale)});
    };
    if (point_release) {
        auto at = screen((point_release->x - origin.x) * 16, (point_release->y - origin.y) * 16);
        const auto color = ui::Color::rgb(0xe47125);
        p.box({at.x - 10, at.y - 10, 20, 20}, {0, 0, 0, 0}, 10, color, 1.6f);
        p.line({at.x - 13, at.y}, {at.x + 13, at.y}, color);
        p.line({at.x, at.y - 13}, {at.x, at.y + 13}, color);
    }
    if (inspection->drag) {
        auto draw = [&](const auto& seg) {
            auto a = screen(seg.x0, seg.y0);
            auto c = screen(seg.control_x, seg.control_y);
            auto b = screen(seg.x1, seg.y1);
            const auto n = std::max(1, int(std::ceil(std::min(1024., double(std::hypot(c.x - a.x, c.y - a.y) +
                                                                            std::hypot(b.x - c.x, b.y - c.y))))));
            for (int k = 1; k <= n; ++k) {
                auto v = brush::point_on_span(seg, double(k) / n);
                auto next = screen(v.x, v.y);
                p.line(a, next, blue, 1.75f);
                a = next;
            }
        };
        for (auto& q : inspection->lines.at(inspection->stroke).spans)
            if (inspection->drag->handle == Inspection::Handle::Translate || q.vertex_a == s.vertex_a ||
                q.vertex_b == s.vertex_b || q.vertex_a == s.vertex_b || q.vertex_b == s.vertex_a)
                draw(q);
    }
    const auto& current = inspection->lines.at(inspection->stroke);
    if (point_operation() != Output::PointMove) {
        auto node = [&](int x, int y) {
            auto v = screen(x, y);
            p.box({v.x - 3, v.y - 3, 6, 6}, white, 3, blue, 1.5f);
        };
        for (auto& span : current.spans) {
            node(span.x0, span.y0);
            node(span.x1, span.y1);
        }
    } else if (s.linear) {
        auto c = screen((double(s.x0) + s.x1) * .5, (double(s.y0) + s.y1) * .5);
        p.box({c.x - 5, c.y - 5, 10, 10}, orange, 2, white, 1.5f);
    }
    if (inspection->drag && inspection->drag->handle == Inspection::Handle::Action) {
        auto& edit = inspection->drag->change;
        auto anchor = brush::point_on_span(s, edit.parameter);
        auto v = screen(anchor.x, anchor.y);
        p.box({v.x - 10, v.y - 10, 20, 20}, {}, 10, orange, 2);
        if (edit.operation == Output::PointWidth || edit.operation == Output::PointOpacity) {
            auto caption = edit.operation == Output::PointOpacity
                               ? std::to_string(int(std::round(edit.value * 100))) + "%"
                               : number(std::round(edit.value * 100) / 100) + " px";
            auto clip = p.clip();
            ui::Rect tag{std::clamp(v.x - 48, clip.x, std::max(clip.x, clip.x + clip.w - 96)),
                         v.y - 51 < clip.y ? v.y + 17 : v.y - 51, 96, 29};
            p.box(tag, ui::Color::rgb(0x243246, .93f), 7);
            p.text(tag, caption, white, 13, ui::Align::Center);
        }
    }
    markers(p, s, inspection->width, screen);
}

void App::inspection_panel(float w, float& y) {
    auto row = [&](ui::Id id, std::string text, float size = 12) {
        label(id, PropertyBody, {14, y, w - 2, 22}, std::move(text), size);
        y += 24;
    };
    bool editable = inspection_editable();
    row(700, tr(editable ? "pointTool.layer" : "inspection.control_points_read_only"), 14);
    auto action = point_operation();
    if (action != Output::PointMove) {
        const char* hint = action == Output::PointAdd                                       ? "pointTool.insertHere"
                           : action == Output::PointSplit                                   ? "pointTool.cutHere"
                           : action == Output::PointWidth || action == Output::PointOpacity ? "pointTool.adjust"
                                                                                            : "pointTool.vertex";
        row(21409, tr(hint), 12);
        if (action == Output::PointOpacity)
            row(21410, tr("pointTool.alphaNote"), 11);
    }
    if (!inspection || inspection->lines.empty()) {
        row(701, playing                                    ? tr("inspection.stop_playback_to_select_a_line")
                 : inspection && !inspection->error.empty() ? tr("inspection.cannot_read_this_plane_s_controls")
                                                            : tr("inspection.no_strokes_on_this_plane"));
        y += 12;
        return;
    }
    auto& v = *inspection;
    const auto& line = v.lines.at(v.stroke);
    if (editable) {
        auto* ink = brush::ink_layer(project.active().document->data);
        std::string material = tr("pointTool.plain");
        if (ink && ink->vector) {
            auto selected = std::ranges::find(ink->textured_lines, line.line);
            if (selected != ink->textured_lines.end())
                material = display_title(ink->strokes.at(selected - ink->textured_lines.begin())->name);
        }
        std::vector<std::string> items{material}, presets{""};
        for (auto& item : keys.subtools)
            if (item.tool == Tool::Ink && item.options.ink_style) {
                items.push_back(display_title(item.title));
                presets.push_back(item.id);
            }
        dropdown(21401, PropertyBody, {12, y, w, 29}, std::move(items), 0,
                 [this, presets = std::move(presets)](auto k) {
                     if (k && k < presets.size() && inspection_editable())
                         edit_inspection(inspection->lines.at(inspection->stroke), tr("inspection.edit_material"),
                                         presets[k]);
                 });
        y += 34;
        auto field = [&](ui::Id id, std::string caption, bool node, double size) {
            label(id, PropertyBody, {12, y, w - 66, 27}, caption + "  " + number(size) + " px", 12);
            button(id + 1, PropertyBody, {w - 47, y, 27, 27}, "−",
                   [this, node] { adjust_inspection_width(node, -.1); });
            button(id + 2, PropertyBody, {w - 17, y, 27, 27}, "+", [this, node] { adjust_inspection_width(node, .1); });
            y += 32;
        };
        const auto base = value(line.half_width_bits) / 8.;
        field(21402, tr("inspection.line_width"), false, base);
        if (auto s = v.segment(); s && !s->fixed_width && v.width < s->width.size())
            field(21405, tr("inspection.key_width"), true, base * value(s->width[v.width].scale_bits));
        row(21408, tr("inspection.drag"), 11);
    }
    auto stepper = [&](ui::Id id, std::string title, std::size_t index, std::size_t count, auto change) {
        button(
            id, PropertyBody, {12, y, 30, 28}, "‹",
            [this, index, change] {
                if (inspection && index > 0) {
                    change(*inspection, index - 1);
                    rebuild = true;
                }
            },
            false, index > 0);
        button(
            id + 1, PropertyBody, {w - 18, y, 30, 28}, "›",
            [this, index, count, change] {
                if (inspection && index + 1 < count) {
                    change(*inspection, index + 1);
                    rebuild = true;
                }
            },
            false, index + 1 < count);
        label(id + 2, PropertyBody, {43, y, w - 62, 28},
              title + "  " + std::to_string(index + 1) + " / " + std::to_string(count), 12, ui::Align::Center);
        y += 35;
    };
    stepper(702, tr("inspection.line_2"), v.stroke, v.lines.size(), [](Inspection& v, std::size_t i) {
        if (i < v.lines.size()) {
            v.stroke = i;
            v.span = v.width = 0;
        }
    });
    if (!v.segment()) {
        row(705, tr("inspection.line_has_no_segments"));
        y += 12;
        return;
    }
    const auto& s = *v.segment();
    stepper(706, tr("inspection.segment_2"), v.span, line.spans.size(), [](Inspection& v, std::size_t i) {
        if (v.stroke < v.lines.size() && i < v.lines[v.stroke].spans.size()) {
            v.span = i;
            v.width = 0;
        }
    });
    ui::Widget zoomed{726, PropertyBody, ui::Kind::Canvas, {12, y, w, 96}};
    zoomed.paint = [this](auto& p, auto r) {
        if (inspection && inspection->segment())
            detail(p, r, *inspection, ui::palette(scene().theme()));
    };
    put(std::move(zoomed));
    y += 103;
    row(709,
        tr("inspection.line_3") + std::to_string(line.line) + tr("inspection.segment_3") + std::to_string(s.subcurve));
    row(710, std::string(s.linear ? tr("inspection.straight_line") : tr("inspection.quadratic")) +
                 tr("inspection.layer_coords_16"));
    auto vertex = [&](ui::Id id, std::string title, int x, int yy, ui::Color color) {
        ui::Widget mark{id, PropertyBody, ui::Kind::Canvas, {16, y + 6, 10, 10}};
        mark.paint = [color](auto& p, auto r) { p.box(r, color, 4); };
        put(std::move(mark));
        label(id + 1, PropertyBody, {33, y, w - 21, 22}, title + "   " + std::to_string(x) + " , " + std::to_string(yy),
              12);
        y += 23;
    };
    vertex(711, tr("inspection.start"), s.x0, s.y0, blue);
    if (!s.linear)
        vertex(713, tr("inspection.control_points"), s.control_x, s.control_y, orange);
    vertex(715, tr("inspection.end"), s.x1, s.y1, blue);
    y += 8;
    const double base = value(line.half_width_bits) / 8.;
    row(717,
        std::string(s.fixed_width ? tr("inspection.fixed_width") : tr("inspection.base_width")) + number(base) + " px",
        13);
    row(718, tr("inspection.half_width_bits_0x") + word(line.half_width_bits));
    if (!s.fixed_width && !s.width.empty()) {
        y += 6;
        stepper(719, tr("inspection.width"), v.width, s.width.size(), [](Inspection& v, std::size_t i) {
            if (v.segment() && i < v.segment()->width.size())
                v.width = i;
        });
        const auto& key = s.width.at(v.width);
        row(722, tr("inspection.node") + std::to_string(key.id) + "   t = " + number(value(key.parameter_bits)));
        row(723, tr("inspection.scale") + number(value(key.scale_bits)));
        row(724, tr("inspection.width_here") + number(base * value(key.scale_bits)) + " px", 13);
    } else if (!s.fixed_width)
        row(725, tr("inspection.no_width_keys_available"));
    y += 14;
}
}  // namespace retas::studio
