#include "app.hpp"
#include "../project/movement.hpp"
#include "vector_target.hpp"
#include "../../tools/layer_reference.hpp"
#include "../../tools/vector/drawing_index.hpp"
#include "retas/guide_tool.hpp"
#include "retas/layer_move.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numeric>
#include <set>
#include <utility>

namespace retas::studio {
namespace {
using Hit = std::pair<std::size_t, std::size_t>;
using P = ContinuousViewPoint;
using Handle = TransformBox::Handle;
using Line = brush::NativeStroke;
template <class T> void combine(std::set<T>& selection, const std::set<T>& other, int mode) {
    if (!mode)
        selection.clear();
    for (const auto& id : other) {
        if (mode == 2)
            selection.erase(id);
        else if (mode != 3 || !selection.erase(id))
            selection.insert(id);
    }
}
P point(const CommonElement& owner, int x, int y) {
    return {owner.x + x / 16., owner.y + y / 16.};
}
double distance(P a, P b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}
P grip(const TransformBox& box, double zoom) {
    auto a = box.corners[0], b = box.corners[1];
    const double dx = b.x - a.x, dy = b.y - a.y;
    const auto offset = 28 / (zoom * std::max(1.e-6, std::hypot(dx, dy)));
    return {std::midpoint(a.x, b.x) + dy * offset, std::midpoint(a.y, b.y) - dx * offset};
}
Rect rectangle(P a, P b, const BaseInfo& page) {
    auto edge = [](double n, int size) { return int(std::clamp(std::floor(n), 0., double(size - 1))); };
    int x = edge(a.x, page.width()), y = edge(a.y, page.height()), u = edge(b.x, page.width()),
        v = edge(b.y, page.height());
    return {std::min(x, u), std::min(y, v), std::abs(x - u) + 1, std::abs(y - v) + 1};
}
}  // namespace
struct App::ObjectEdit {
    enum class Action { Idle, Layer, Range, Direction, Handle };
    DrawingKey owner;
    std::uint64_t session{};
    int layer{}, plane{};
    Action action{Action::Idle};
    P start, tip;
    Handle handle{Handle::Translate};
    TransformBox box, original;
    std::vector<Line> traces;
    std::set<int> lines, vertices;
    std::vector<std::size_t> layers;
    bool compatible(const App& app) const {
        if (session != app.project_serial || app.project.active_id() != owner.id || !app.project.current(owner) ||
            app.project.blank())
            return false;
        const auto& data = app.project.active().document->data;
        return layer == data.current_layer && plane == data.layers.at(layer).current_plane;
    }
    void locate(const App& app) {
        const auto& data = app.project.active().document->data;
        owner = app.project.key(app.project.active_id());
        session = app.project_serial;
        layer = data.current_layer;
        plane = data.layers.at(layer).current_plane;
    }
    void sync(const App& app) {
        locate(app);
        const auto& l = app.project.active().document->data.layers.at(layer);
        traces.clear();
        if (lines.empty())
            return;
        auto all = brush::drawing_strokes(l, plane);
        double x = INFINITY, y = x, right = -x, bottom = -x;
        for (auto& line : all)
            if (lines.contains(line.line)) {
                const double w = std::max(1., std::bit_cast<float>(line.half_width_bits) / 16.);
                auto include = [&](P p) {
                    x = std::min(x, p.x - w);
                    y = std::min(y, p.y - w);
                    right = std::max(right, p.x + w);
                    bottom = std::max(bottom, p.y + w);
                };
                for (const auto& s : line.spans) {
                    if (vertices.empty() || vertices.contains(s.vertex_a))
                        include(point(l.common, s.x0, s.y0));
                    if (vertices.empty() || vertices.contains(s.vertex_b))
                        include(point(l.common, s.x1, s.y1));
                    if (vertices.empty() && !s.linear) {
                        // Extrema of the quadratic, not the control polygon, define its frame.
                        auto extreme = [&](double a, double c, double b) {
                            const auto den = a - 2 * c + b;
                            if (!den)
                                return;
                            auto t = (a - c) / den;
                            if (t > 0 && t < 1) {
                                auto q = brush::point_on_span(s, t);
                                include({l.common.x + q.x / 16, l.common.y + q.y / 16});
                            }
                        };
                        extreme(s.x0, s.control_x, s.x1);
                        extreme(s.y0, s.control_y, s.y1);
                    }
                }
                traces.push_back(std::move(line));
            }
        if (!std::isfinite(x)) {
            lines.clear();
            vertices.clear();
            traces.clear();
            return;
        }
        box = original = TransformBox::rectangle(x, y, right - x, bottom - y);
    }
    bool begin_handle(P at, double scale, int mode) {
        if (lines.empty())
            return false;
        if (!vertices.empty())
            return std::ranges::any_of(box.corners, [&](auto p) {
                if (distance(at, p) * scale > ui::TapOptions{}.travel)
                    return false;
                handle = Handle::Translate;
                return true;
            });
        if (mode == 2)
            return false;
        if (distance(grip(box, scale), at) * scale <= ui::TapOptions{}.travel) {
            handle = Handle::Rotate;
            return true;
        }
        for (unsigned i = 0; i < 4; ++i)
            if (distance(box.corners[i], at) * scale <= ui::TapOptions{}.travel) {
                handle = Handle(i);
                return true;
            }
        return false;
    }
    void change_points(Document& doc, const Homography& h) const {
        Document staged(doc.data);
        staged.set_history_limit(1);
        const auto origin = doc.data.layers.at(layer).common;
        for (auto trace : traces) {
            auto vertex = [&](int id, int& x, int& y) {
                if (!vertices.contains(id))
                    return;
                auto p = h.map(point(origin, x, y));
                auto coord = [](double n) {
                    const auto v = std::round(n * 16);
                    if (!(v >= INT32_MIN && v <= INT32_MAX))
                        throw std::invalid_argument("transform.invalid");
                    return int(v);
                };
                x = coord(p.x - origin.x);
                y = coord(p.y - origin.y);
            };
            for (auto& part : trace.spans) {
                vertex(part.vertex_a, part.x0, part.y0);
                vertex(part.vertex_b, part.x1, part.y1);
                if (!part.linear && vertices.contains(part.vertex_a) && vertices.contains(part.vertex_b))
                    vertex(part.vertex_a, part.control_x, part.control_y);
            }
            brush::replace_path(staged, trace.line, trace, tool_name(Tool::Object));
        }
        if (staged.can_undo())
            doc.transact(
                tool_name(Tool::Object), [&](auto& d) { d = std::move(staged.data); },
                HistorySelection::PreserveCurrent);
    }
};
void App::select_objects(std::span<const Hit> found, const ToolParameters& cfg) {
    if (!project.editable() || project.blank())
        return;
    auto& data = project.active().document->data;
    ArtChecks next = checked_art(), changes;
    if (!cfg.object_combine)
        next = {};
    for (auto [i, j] : found) {
        const auto& layer = data.layers.at(i);
        if (cfg.object_folder && layer.appearance.group)
            changes.groups.insert(layer.appearance.group);
        else
            changes.layers.insert(layer.common.runtime_identity);
    }
    combine(next.layers, changes.layers, cfg.object_combine);
    combine(next.groups, changes.groups, cfg.object_combine);
    if (!found.empty() && cfg.object_combine != 2) {
        auto [i, j] = found.front();
        const auto& layer = data.layers.at(i);
        if (next.layers.contains(layer.common.runtime_identity) || next.groups.contains(layer.appearance.group))
            project.select_plane(i, j);
    }
    art_checks[project.active_id()] = std::move(next);
    rebuild = true;
    scene().invalidate(Canvas);
}
void App::cancel_object_edit() {
    if (!object_edit)
        return;
    // A layout pass cancels a live press but must retain a completed
    // object selection until the next drag in the same drawing.
    if (object_edit->action != ObjectEdit::Action::Idle || !project.active_id() ||
        keys.target(options.tool) != Tool::Object || !object_edit->compatible(*this) ||
        !(process_for(Tool::Object).parameters.object_targets & objects::vector))
        object_edit.reset();
}

bool App::object_input(const ui::Event& e, ui::Point canvas) {
    using ui::Input::Down;
    using ui::Input::Up;
    using Action = ObjectEdit::Action;
    const auto& options_at_press = view_config.parameters;
    const auto allowed = options_at_press.object_targets;
    const auto blank = options_at_press.blank_gestures;
    auto& doc = *project.active().document;
    auto& d = doc.data;
    const auto scale = paper.w / d.base.width();
    const auto at = P{canvas.x, canvas.y};
    if (e.type == Down) {
        if (!object_edit || !object_edit->compatible(*this)) {
            object_edit = std::make_shared<ObjectEdit>();
            object_edit->locate(*this);
        }
        auto& state = *object_edit;
        state.start = state.tip = at;
        auto arm = [&](Action action) {
            state.locate(*this);
            state.action = action;
            state.original = state.box;
            helper_drag = true;
            scene().invalidate(Canvas);
            return true;
        };
        if ((allowed & objects::vector) && state.begin_handle(at, scale, options_at_press.object_vector))
            return arm(Action::Handle);
        if (allowed & objects::ruler) {
            auto under = hit_guide(doc.guide, truncate_view_point(at.x, at.y), d.base.dpi, scale);
            if (under) {
                object_edit.reset();
                return false;
            }
        }
        auto hit = hit_art(d, {at.x, at.y}, &view_config);
        if (hit) {
            auto [i, j] = *hit;
            const auto& layer = d.layers.at(i);
            const auto& plane = layer.planes.at(j);
            const auto kind = object_type(layer, plane);
            const bool movable = !layer.common.flags[0] && !plane.common.flags[0] && !layer.appearance.lock_alpha;
            if (kind == objects::vector && eligible_vector(layer, plane)) {
                if (int(i) != state.layer || int(j) != state.plane) {
                    project.select_plane(i, j);
                    state.lines.clear();
                    state.vertices.clear();
                    inspection.reset();
                    rebuild = true;
                }
                if (options_at_press.object_vector == 1 || options_at_press.object_vector >= 3) {
                    object_edit.reset();
                    inspect_pointer(Down, at, scale);
                    return true;
                }
                const VectorPoint grid{16 * (at.x - layer.common.x), 16 * (at.y - layer.common.y)};
                auto index = strokes.spatial(project);
                auto paths = index ? index->nearest(doc, grid, j) : brush::drawing_strokes(layer, j);
                auto target = brush::nearest_span(paths, grid);
                if (!target)
                    return true;
                const auto id = paths[target->stroke].line;
                if (!(state.lines.contains(id) && !state.vertices.empty())) {
                    if (!state.lines.contains(id) || options_at_press.object_combine != 0)
                        combine(state.lines, {id}, options_at_press.object_combine);
                    state.vertices.clear();
                }
                state.sync(*this);
                state.handle = Handle::Translate;
                if (!state.lines.contains(id)) {
                    scene().invalidate(Canvas);
                    return true;
                }
                return arm(Action::Handle);
            }
            state.lines.clear();
            state.vertices.clear();
            state.traces.clear();
            select_objects(std::span(&*hit, 1), options_at_press);
            if (!movable || options_at_press.object_combine == 2)
                return true;
            if (kind == objects::image && d.current_layer == int(i)) {
                begin_transform(true, ReferenceTarget{ReferenceTarget::Kind::Image, project.active_id(), i});
                if (free_transform)
                    transform_input(e, canvas);
                return true;
            }
            if (kind == objects::text && d.current_layer == int(i) && e.clicks >= 2) {
                object_edit.reset();
                type_at({}, true);
                return true;
            }
            state.layers.clear();
            const auto& checked = checked_art();
            if (checked.empty())
                return true;
            bool tapped = false;
            for (auto& [n, _] : selected_art(d, checked, ArtUse::Clipboard)) {
                const auto& owner = d.layers.at(n);
                if (!layer_move_eligible(owner) || owner.image_material() || owner.common.flags[0] ||
                    !owner.common.flags[1] || !owner.appearance.visible() ||
                    std::ranges::any_of(owner.planes, [](auto& p) { return p.common.flags[0]; }))
                    continue;
                tapped |= n == i;
                state.layers.push_back(n);
            }
            if (tapped)
                return arm(Action::Layer);
            return true;
        }
        if ((allowed & objects::ruler) && (blank & objects::parallel)) {
            auto it = guides.find(project.active_id());
            if (it != guides.end() && it->second.kind == Output::Parallel && ruler_visible(it->second))
                return arm(Action::Direction);
        }
        if ((allowed & objects::ruler) && doc.guide.enabled && keys.current(options.tool).empty()) {
            object_edit.reset();
            return false;
        }
        if (blank & objects::range)
            return arm(Action::Range);
        if (!options_at_press.object_combine) {
            object_edit.reset();
            reset_art_checks();
            rebuild = true;
        }
        return true;
    }
    if (!object_edit || object_edit->action == Action::Idle)
        return false;
    if (!object_edit->compatible(*this)) {
        cancel_helpers();
        return true;
    }
    auto& state = *object_edit;
    state.tip = at;
    if (view_config.input == Form::Horizontal)
        state.tip.y = state.start.y;
    if (view_config.input == Form::Vertical)
        state.tip.x = state.start.x;
    const bool moved = distance(state.start, state.tip) * scale >= 2.;
    if (moved && options_at_press.object_snap && state.action != Action::Direction && state.action != Action::Range) {
        auto it = guides.find(project.active_id());
        if (it != guides.end() && it->second.enabled && ruler_visible(it->second)) {
            auto q = it->second.project({state.tip.x, state.tip.y}, {state.start.x, state.start.y});
            state.tip = {q.x, q.y};
        }
    }
    if (state.action == Action::Layer) {
        const auto pitch = movement::pitch(doc.data, state.layers);
        state.tip = {state.start.x + movement::snap(state.tip.x - state.start.x, pitch),
                     state.start.y + movement::snap(state.tip.y - state.start.y, pitch)};
    }
    if (state.action == Action::Handle) {
        const auto method = (e.modifiers & ui::Shift) ? TransformBox::Mode::LightTable : TransformBox::Mode::Scale;
        if (auto next = state.original.drag(state.handle, state.start, state.tip, state.original.corners, method))
            state.box = *next;
    }
    scene().invalidate(Canvas);
    if (e.type != Up)
        return true;
    helper_drag = false;
    const auto action = std::exchange(state.action, Action::Idle);
    if (!moved) {
        state.box = state.original;
        if (action == Action::Range && !options_at_press.object_combine) {
            object_edit.reset();
            reset_art_checks();
            rebuild = true;
        }
        return true;
    }
    if (action == Action::Direction) {
        auto it = guides.find(project.active_id());
        if (it != guides.end())
            it->second.points = {{state.start.x, state.start.y}, {state.tip.x, state.tip.y}};
        return true;
    }
    if (action == Action::Layer) {
        const double dx = state.tip.x - state.start.x, dy = state.tip.y - state.start.y;
        auto staged = doc;
        auto before = staged.data;
        auto attached = staged.attached_temporary_layers();
        if (movement::move_layers(staged, state.layers, dx, dy)) {
            staged.commit_layer_move(std::move(before), std::move(attached), tool_name(Tool::Object));
            std::swap(doc, staged);
            object_edit.reset();
            refresh();
        }
        return true;
    }
    if (action == Action::Range) {
        const auto& layer = d.layers.at(d.current_layer);
        if (blank & objects::layers || !(allowed & objects::vector) || !eligible_vector(layer, *d.active_plane())) {
            if (blank & objects::layers)
                pick_area({state.start.x, state.start.y}, {state.tip.x, state.tip.y}, Form::Box);
            return true;
        }
        auto bounds = rectangle(state.start, state.tip, d.base);
        std::set<int> marked;
        if (blank & objects::points) {
            auto in = [&](int x, int y) {
                auto p = point(layer.common, x, y);
                return p.x >= bounds.x && p.y >= bounds.y && p.x < bounds.x + bounds.width &&
                       p.y < bounds.y + bounds.height;
            };
            auto all = brush::drawing_strokes(layer, layer.current_plane);
            for (auto& line : all)
                for (auto& span : line.spans) {
                    if (in(span.x0, span.y0))
                        marked.insert(span.vertex_a);
                    if (in(span.x1, span.y1))
                        marked.insert(span.vertex_b);
                }
            combine(state.vertices, marked, options_at_press.object_combine);
            state.lines.clear();
            for (auto& line : all)
                for (auto& span : line.spans)
                    if (state.vertices.contains(span.vertex_a) || state.vertices.contains(span.vertex_b))
                        state.lines.insert(line.line);
        } else {
            auto selection = rectangle_selection(bounds);
            selection.vector_flags = 0x322;
            std::size_t plane = layer.current_plane;
            marked = indicated_lines(marked_drawing(d.base, layer, std::span(&plane, 1), selection));
            combine(state.lines, marked, options_at_press.object_combine);
            state.vertices.clear();
        }
        state.sync(*this);
        return true;
    }
    if (action == Action::Handle && state.box.content != Homography{}) {
        const auto matrix = state.box.content;
        if (!state.vertices.empty())
            state.change_points(doc, matrix);
        else
            doc.transact(
                tool_name(Tool::Object),
                [&](auto& data) { transform_objects(data, state.lines, matrix, options_at_press.scale_width); },
                HistorySelection::PreserveCurrent);
        state.sync(*this);
        refresh();
    }
    return true;
}

void App::paint_objects(ui::Painter& p) {
    if (!object_edit || !object_edit->compatible(*this) || playing ||
        (keys.target(options.tool) != Tool::Object && effective_tool != Tool::Object))
        return;
    const auto& state = *object_edit;
    const auto& d = project.active().document->data;
    const auto& l = d.layers.at(state.layer);
    const auto zoom = paper.w / d.base.width();
    auto screen = [&](P q) { return paper_transform.map({float(paper.x + zoom * q.x), float(paper.y + zoom * q.y)}); };
    auto color = ui::Color::rgb(0x388ce8);
    auto handle = [&](P q, float r = 4.f) {
        auto center = screen(q);
        p.box({center.x - r, center.y - r, 2 * r, 2 * r}, color, r, ui::Color::rgb(0xffffff), 1);
    };
    auto rectangle = [&](const Quadrilateral& corners) {
        for (auto i = 0u; i < 4; ++i)
            p.line(screen(corners[i]), screen(corners[(i + 1) % 4]), color, 1.);
    };
    if (state.action == ObjectEdit::Action::Range || state.action == ObjectEdit::Action::Direction) {
        if (state.action == ObjectEdit::Action::Direction)
            p.line(screen(state.start), screen(state.tip), color, 1.7f);
        else
            rectangle({state.start, P{state.tip.x, state.start.y}, state.tip, P{state.start.x, state.tip.y}});
    }
    if (state.action == ObjectEdit::Action::Layer) {
        for (auto i : state.layers) {
            const auto& owner = d.layers.at(i).common;
            rectangle(TransformBox::rectangle(owner.x + state.tip.x - state.start.x,
                                              owner.y + state.tip.y - state.start.y, owner.width, owner.height)
                          .corners);
        }
    }
    if (state.lines.empty())
        return;
    const auto& h = state.box.content;
    for (auto& line : state.traces)
        for (auto& span : line.spans) {
            auto pos = [&](int x, int y, int id) {
                auto q = point(l.common, x, y);
                return state.vertices.empty() || state.vertices.contains(id) ? h.map(q) : q;
            };
            auto a = pos(span.x0, span.y0, span.vertex_a), b = pos(span.x1, span.y1, span.vertex_b);
            const auto c = pos(span.control_x, span.control_y, -1);
            const auto count =
                span.linear
                    ? 1
                    : std::clamp(int(std::min(512., std::ceil(std::sqrt(zoom * (distance(a, c) + distance(c, b)))))), 2,
                                 512);
            auto last = screen(a);
            for (int n = 1; n <= count; ++n) {
                const auto t = double(n) / count, u = 1. - t;
                auto v = screen(span.linear ? b
                                            : P{u * u * a.x + 2 * t * u * c.x + t * t * b.x,
                                                u * u * a.y + 2 * t * u * c.y + t * t * b.y});
                p.line(last, v, color, 1.5f);
                last = v;
            }
            if (state.vertices.contains(span.vertex_a))
                handle(a);
            if (state.vertices.contains(span.vertex_b))
                handle(b);
        }
    if (state.vertices.empty() && view_config.parameters.object_vector != 2) {
        rectangle(state.box.corners);
        for (auto corner : state.box.corners)
            handle(corner);
        auto rotation = grip(state.box, zoom);
        auto a = state.box.corners[0], b = state.box.corners[1];
        p.line(screen({(a.x + b.x) * .5, (a.y + b.y) * .5}), screen(rotation), color, 1);
        handle(rotation, 5);
    }
}
}  // namespace retas::studio
