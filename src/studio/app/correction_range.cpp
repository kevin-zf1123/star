#include "app.hpp"
#include "../../vector/geometry/vector_temporary_coordinates.hpp"
#include "retas/numeric.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

namespace retas::studio {
namespace {
using P = ContinuousViewPoint;
using Screen = ui::Point;
int coordinate(double v) {
    if (!std::isfinite(v) || v <= INT32_MIN || v >= INT32_MAX)
        throw std::invalid_argument(tr("drawing_tools.coordinates_outside_the_native_range"));
    return int(v);
}

// The constraint is in client coordinates. The two arithmetic profiles
// choose the 45-degree sector at different precision.
P snap(P a, P b, StylosInputPlatform platform) {
    using numeric_detail::binary64;
    const auto dx = b.x - a.x, dy = b.y - a.y;
    const auto radius = std::sqrt(binary64(binary64(dx * dx) + binary64(dy * dy)));
    const bool mac = platform == StylosInputPlatform::MacI386;
    int degrees{};
    if (mac) {
        float angle = dy < 0 ? 270.f : 90.f;
        if (dx != 0) {
            angle = std::atan(float(dy / dx)) * 180.f / std::numbers::pi_v<float>;
            if (dx < 0)
                angle += 180.f;
            else if (angle < 0)
                angle += 360.f;
        }
        degrees = coordinate(float(angle + 22.5f)) / 45 * 45;
    } else {
        double angle = dy < 0 ? 270. : 90.;
        if (dx != 0) {
            angle = std::atan(dy / dx) * double(std::bit_cast<float>(0x42652ee0u));
            if (dx < 0)
                angle += 180.;
            else if (angle < 0)
                angle += 360.;
        }
        degrees = coordinate(angle + 22.5) / 45 * 45;
    }
    switch (degrees) {
    case 0:
        return {a.x + radius, a.y};
    case 90:
        return {a.x, a.y + radius};
    case 180:
        return {a.x - radius, a.y};
    case 270:
        return {a.x, a.y - radius};
    }
    const auto rad =
        mac ? float(degrees) * std::numbers::pi_v<float> / 180.f : float(degrees) * std::bit_cast<float>(0x3c8efa35u);
    return {a.x + coordinate(std::cos(double(rad)) * radius), a.y + coordinate(std::sin(double(rad)) * radius)};
}
}  // namespace

struct App::CorrectionOutline {
    int kind{};
    DrawingKey owner;
    std::uint64_t serial{}, selection{};
    int layer{}, plane{};
    StrokeOptions edit;
    std::vector<P> vertices;
    P tip{};
    bool closing{};

    bool current(const App& a) const {
        if (serial != a.project_serial || a.project.active_id() != owner.id || !a.project.current(owner) ||
            !a.project.editable())
            return false;
        const auto& doc = *a.project.active().document;
        return doc.region_selection_generation() == selection && doc.data.current_layer == layer &&
               doc.data.layers.at(layer).current_plane == plane;
    }
};
bool App::polygon_pending() const {
    return correction && correction->kind == 2 && !helper_drag;
}
void App::back_polygon() {
    if (!polygon_pending())
        return;
    if (!correction->current(*this) || correction->vertices.size() <= 1) {
        cancel_helpers();
        rebuild = true;
    } else {
        correction->vertices.pop_back();
        retract_join_vertex();
    }
    if (scene().contains(Canvas))
        scene().invalidate(Canvas);
}

bool App::correction_input(const ui::Event& event, Screen doc) {
    using enum ui::Input;
    if (!correction) {
        if (event.type != Down)
            return false;
        if (effective_tool != Tool::Join && effective_tool != Tool::Smooth && effective_tool != Tool::Width)
            return false;
        auto edit = options;
        edit.joint = keys.joint;
        edit.smooth = keys.smooth;
        keys.contact(contact_subtool, edit, effective_tool);
        const int form = effective_tool == Tool::Join     ? edit.joint.range.pen_type
                         : effective_tool == Tool::Smooth ? edit.smooth.pen_type
                                                          : edit.width.range.pen_type;
        if (!form)
            return false;
        if (form < 1 || form > 3)
            throw std::invalid_argument(tr("drawing_tools.operation_unavailable_on_this_plane"));
        capture_join_targets(edit);
        const auto& data = *project.active().document;
        auto next = std::make_shared<CorrectionOutline>();
        next->kind = form;
        next->owner = project.key(project.active_id());
        next->serial = project_serial;
        next->selection = data.region_selection_generation();
        next->layer = data.data.current_layer;
        next->plane = data.data.layers.at(next->layer).current_plane;
        next->edit = std::move(edit);
        next->edit.tool = effective_tool;
        correction = std::move(next);
        if (form == 2)
            message(tr("correction.guidance"));
    }
    auto& path = *correction;
    if (!path.current(*this)) {
        cancel_helpers();
        message(tr("drawing_tools.the_drawing_changed_operation_canceled"));
        return true;
    }
    if (event.type == PenAxis && path.edit.tool == Tool::Join && helper_drag) {
        // A stationary pressure/tilt packet changes the response, not the
        // last rectangle corner or the freehand outline.
        join_contact(path.edit, event, doc, tablet_pressure(event));
        return true;
    }
    if (event.type != Down && event.type != Move && event.type != Up)
        return true;
    if (event.type == Down)
        helper_drag = true;
    if (path.kind == 1) {
        path.tip = {doc.x, doc.y};
        if (event.type == Down)
            path.vertices.push_back({std::floor(doc.x), std::floor(doc.y)});
    } else {
        auto& points = path.vertices;
        const auto view = transform_view();
        const double zoom = std::hypot(view.m[0], view.m[3]);
        const double half = path.kind == 2 && std::fmod(std::floor(1. / zoom), 2.) ? .5 : 0;
        P point{std::floor(doc.x) + half, std::floor(doc.y) + half};
        auto screen = view.map(point);
        if (!points.empty() && (contact_modifiers(event.modifiers) & keys.shift_ink_mask)) {
            screen = snap(view.map(points.back()), screen, path.edit.pen.input_platform);
            point = view.inverse().map(screen);
        }
        path.tip = point;
        if (path.kind == 3 || event.type == Down) {
            const auto start = points.empty() ? screen : view.map(points.front());
            if (path.kind == 2 && !points.empty() &&
                (event.clicks >= 2 ||
                 (points.size() >= 3 && std::hypot(screen.x - start.x, screen.y - start.y) <= 8.))) {
                path.closing = true;
            } else if (points.empty() || !numeric_detail::native_point_axis_matches(points.back().x, point.x) ||
                       !numeric_detail::native_point_axis_matches(points.back().y, point.y)) {
                points.push_back(point);
            }
        }
    }
    if (path.edit.tool == Tool::Join && helper_drag) {
        const bool pen = event.device == ui::Device::Pen || event.device == ui::Device::Eraser;
        join_contact(path.edit, event, doc, pen ? tablet_pressure(event) : 1.);
    }
    scene().invalidate(Canvas);
    if (event.type == Up && helper_drag) {
        helper_drag = false;
        if (path.kind != 2 || path.closing)
            finish_polygon();
        else
            rebuild = true;
    }
    return true;
}

bool App::outline_region(StrokeOptions& edit) const {
    const auto& path = correction;
    if (!path)
        return false;
    if (!path->current(*this) || path->vertices.empty())
        return false;
    auto& doc = *project.active().document;
    const auto& layer = doc.data.layers.at(path->layer).common;
    const auto target = vector_temporary_detail::common(doc, layer);
    auto points = path->vertices;
    const auto first = path->vertices.front(), last = path->tip;
    const auto view = transform_view();
    const bool rectangle = path->kind == 1;
    const bool rotated = rectangle && (view.m[1] || view.m[3]);
    if (rotated) {
        const auto a = view.map(first), b = view.map(last);
        const auto inverse = view.inverse();
        const double right = b.x + (a.x == b.x), bottom = b.y + (a.y == b.y);
        points = {first, inverse.map({right, a.y}), inverse.map({right, bottom}), inverse.map({a.x, bottom})};
    }
    if (rectangle && !rotated)
        points.push_back(last);
    if ((!rectangle || rotated) && points.size() < 3)
        return false;
    auto vertices = std::make_shared<std::vector<MaskPoint>>();
    vertices->reserve(points.size());
    int x0 = INT32_MAX, y0 = INT32_MAX, x1 = INT32_MIN, y1 = INT32_MIN;
    for (const auto p : points) {
        MaskPoint v{coordinate(p.x - layer.x), coordinate(p.y - layer.y)};
        x0 = std::min(x0, v.x);
        y0 = std::min(y0, v.y);
        x1 = std::max(x1, v.x);
        y1 = std::max(y1, v.y);
        vertices->push_back(v);
    }
    // Rectangles use half-open bounds, with one sample for a click.
    // A lasso or polygon passes an inclusive vertex box to the worker.
    if (!rotated) {
        x1 += int(!rectangle || x0 == x1);
        y1 += int(!rectangle || y0 == y1);
    }
    x0 = std::clamp(x0, 0, target.width);
    y0 = std::clamp(y0, 0, target.height);
    x1 = std::clamp(x1, 0, target.width);
    y1 = std::clamp(y1, 0, target.height);
    if (x1 <= x0 || y1 <= y0)
        return false;
    if (!rectangle || rotated)
        edit.range_polygon = std::move(vertices);
    edit.range_bounds = {x0, y0, x1 - x0, y1 - y0};
    return true;
}
void App::finish_polygon() {
    if (!correction || helper_drag)
        return;
    auto edit = correction->edit;
    const bool valid = outline_region(edit);
    correction.reset();
    end_join(valid ? &edit : nullptr);
    if (scene().contains(Canvas))
        scene().invalidate(Canvas);
    rebuild = true;
    if (valid) {
        auto label = tool_name(edit.tool);
        queue_filter(std::move(edit), std::move(label));
    }
}

void App::paint_correction(ui::Painter& p) {
    if (!correction || !correction->current(*this) || correction->vertices.empty())
        return;
    auto& path = *correction;
    auto view = transform_view();
    auto to_screen = [&](P v) {
        auto q = view.map(v);
        return Screen{float(q.x), float(q.y)};
    };
    auto first = to_screen(path.vertices.front()), last = to_screen(path.tip);
    const auto blue = ui::Color::rgb(0x317fe3);
    if (path.kind == 1) {
        p.box({std::min(first.x, last.x), std::min(first.y, last.y), std::max(1.f, std::abs(first.x - last.x)),
               std::max(1.f, std::abs(first.y - last.y))},
              ui::Color::rgb(0x317fe3, .14f), 0, blue, 1.5f);
        return;
    }
    auto previous = first;
    for (auto vertex : path.vertices) {
        auto at = to_screen(vertex);
        if (previous != at)
            p.line(previous, at, blue, 1.5f);
        if (path.kind == 2) {
            float r = vertex == path.vertices.front() ? 4.f : 2.5f;
            p.box({at.x - r, at.y - r, 2 * r, 2 * r}, blue, r, ui::Color::rgb(0xffffff), 1);
        }
        previous = at;
    }
    p.line(previous, last, blue, 1.5f);
    if (path.vertices.size() > 1)
        p.line(last, first, ui::Color::rgb(0x317fe3, .52f), 1.3f);
}
}  // namespace retas::studio
