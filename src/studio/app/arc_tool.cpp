#include "app.hpp"
#include "../render/lettering.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace retas::studio {
namespace {
using P = ui::Point;
using Handle = App::ArcHandle;
constexpr double degree = std::numbers::pi / 180.;
double heading(P c, P p) {
    return std::atan2(double(p.x) - c.x, double(c.y) - p.y) / degree;
}
unsigned wrap(double d) {
    auto v = std::lround(std::remainder(d, 360.));
    return unsigned((v + 360) % 360);
}
P on_circle(P c, double radius, double degrees) {
    return {float(c.x + radius * std::sin(degrees * degree)), float(c.y - radius * std::cos(degrees * degree))};
}
struct Layout {
    P center;
    TextArc arc;
    double scale;
    double radius() const { return arc.radius * scale; }
    double ang(double fraction) const { return double(arc.start) + (arc.inward ? -1 : 1) * fraction * arc.sweep; }
    std::array<std::pair<Handle, P>, 5> handles(double zoom) const {
        const auto span = radius();
        const auto gap = std::min(span * .65, 16. / zoom);
        const auto side = arc.inward ? -1. : 1.;
        return {{{Handle::Centre, center},
                 {Handle::Radius, on_circle(center, span, ang(.25))},
                 {Handle::Start, on_circle(center, span - gap, ang(0))},
                 {Handle::Rotate, on_circle(center, span + side * gap, ang(.5))},
                 {Handle::End, on_circle(center, span + gap, ang(1))}}};
    }
};
Layout arc_geometry(const ProcessSettings& cfg, P a, P b) {
    Layout layout{a, cfg.view.arc, 1.};
    double dx = double(b.x) - a.x, dy = double(b.y) - a.y;
    double r = 0;
    if (cfg.input == Form::Box) {
        layout.center = {float(a.x + dx * .5), float(a.y + dy * .5)};
        r = std::min(std::abs(dx), std::abs(dy)) * .5;
    } else if (cfg.input == Form::Line)
        r = std::hypot(dx, dy);
    if (r >= 1)
        layout.arc.radius = unsigned(std::min(65535., std::round(r)));
    return layout;
}
std::optional<Layout> existing(const DocumentData& d, const std::optional<App::ArcEdit>& edit) {
    auto* p = d.active_plane();
    if (!p || !p->arc || p->family != lettering::plane || p->opaque || p->common.flags[0] || !p->common.flags[1])
        return {};
    auto& layer = d.layers.at(d.current_layer);
    if (layer.common.flags[0] || layer.opaque || !layer.common.flags[1] || !layer.appearance.visible())
        return {};
    const auto scale = d.base.dpi / p->common.resolution;
    if (!std::isfinite(scale) || scale <= 0 || !text_raster_cache(layer, *p, d.base.dpi))
        return {};
    const auto center = edit ? edit->centre : decode_text_parameters(p->specific).text_anchor;
    return Layout{{float(layer.common.x + scale * center[0]), float(layer.common.y + scale * center[1])},
                  edit ? edit->now : *p->arc,
                  scale};
}
}  // namespace
void App::place_arc(P a, P b) {
    auto layout = arc_geometry(view_config, a, b);
    view_config.view.arc = layout.arc;
    type_at(layout.center);
}
void App::draw_text_circle(ui::Painter& p, double zoom) {
    if (!(zoom > 0))
        return;
    std::optional<Layout> view;
    if (!arc_edit && helper_drag && !helper.empty() && view_config.output == Output::CircularText)
        view = arc_geometry(view_config, helper.front(), helper.back());
    else
        view = existing(project.active().document->data, arc_edit);
    if (!view)
        return;
    auto map = [&](P at) { return paper_transform.map({float(paper.x + at.x * zoom), float(paper.y + at.y * zoom)}); };
    auto previous = map(on_circle(view->center, view->radius(), view->ang(0)));
    const int n = int(std::clamp(std::ceil(view->radius() * zoom * .9), 48., 720.));
    for (int k = 1; k <= n; ++k) {
        auto turn = 360. * k / n;
        auto angle = view->arc.start + (view->arc.inward ? -turn : turn);
        auto next = map(on_circle(view->center, view->radius(), angle));
        const bool active = turn <= view->arc.sweep;
        p.line(previous, next, ui::Color::rgb(0x307ee2, active ? .85f : .34f), active ? 1.6f : 1.f);
        previous = next;
    }
    for (auto [handle, v] : view->handles(zoom)) {
        auto loc = map(v);
        auto color = ui::Color::rgb(handle == Handle::Rotate ? 0xe77924 : 0x2868c5);
        if (handle == Handle::Centre) {
            p.line({loc.x - 9, loc.y}, {loc.x + 9, loc.y}, color, 2);
            p.line({loc.x, loc.y - 9}, {loc.x, loc.y + 9}, color, 2);
        } else {
            if (handle != Handle::Radius) {
                auto edge = map(on_circle(view->center, view->radius(), heading(view->center, v)));
                p.line(edge, loc, color, 1.7f);
            }
            p.box({loc.x - 5, loc.y - 5, 10, 10}, ui::Color::rgb(0xffffff), handle == Handle::Radius ? 1 : 5, color, 2);
        }
    }
}
bool App::edit_arc(const ui::Event& e, P at) {
    auto& doc = *project.active().document;
    auto& d = doc.data;
    if (e.type != ui::Input::Down && !arc_edit)
        return false;
    if (!project.editable() || !d.active_plane()) {
        if (arc_edit) {
            cancel_helpers();
            return true;
        }
        return false;
    }
    if (e.type == ui::Input::Down) {
        auto view = existing(d, {});
        if (!view)
            return false;
        auto zoom = paper.w / d.base.width();
        if (!(zoom > 0))
            return false;
        const auto& plane = *d.active_plane();
        auto center = decode_text_parameters(plane.specific).text_anchor;
        double best = std::max(9.f, ui::TapOptions{}.travel);
        for (auto [key, p] : view->handles(zoom)) {
            auto dist = zoom * std::hypot(at.x - p.x, at.y - p.y);
            if (dist > best)
                continue;
            best = dist;
            arc_edit = ArcEdit{key,
                               view->arc,
                               view->arc,
                               center,
                               center,
                               plane.common.runtime_identity,
                               heading(view->center, at),
                               float(view->scale)};
        }
        if (!arc_edit)
            return false;
        helper = {at};
        helper_owner = project.key(project.active_id());
        helper_drag = true;
        return true;
    }
    auto prior = existing(d, {});
    if (!helper_owner || !project.current(*helper_owner) || helper_owner->id != project.active_id() ||
        d.active_plane()->common.runtime_identity != arc_edit->identity || !prior) {
        cancel_helpers();
        return true;
    }
    auto& layer = d.layers.at(d.current_layer);
    auto& plane = *d.active_plane();
    auto& state = *arc_edit;
    auto base = prior->center;
    // Unwrap each packet so handles can pass through the top of the
    // circle without jumping from a nearly full arc to a one-degree arc.
    const auto next_angle = heading(base, at);
    state.accumulated += std::remainder(next_angle - state.angle, 360.);
    state.angle = next_angle;
    const auto delta = state.accumulated;
    auto& arc = state.now;
    const auto& old = state.before;
    const int direction = old.inward ? -1 : 1;
    auto distance = std::hypot(at.x - base.x, at.y - base.y);
    auto origin = helper.front();
    switch (state.handle) {
    case Handle::Centre: {
        auto move = [&](int v, float a, float b) {
            return int(std::clamp(std::round(v + (double(b) - a) / state.scale), double(INT32_MIN), double(INT32_MAX)));
        };
        state.centre = {move(state.origin[0], origin.x, at.x), move(state.origin[1], origin.y, at.y)};
        break;
    }
    case Handle::Radius: {
        auto before = std::hypot(origin.x - base.x, origin.y - base.y);
        arc.radius =
            unsigned(std::clamp(std::round(double(old.radius) + (distance - before) / state.scale), 1., 65535.));
        break;
    }
    case Handle::Start:
        arc.sweep = unsigned(std::clamp(std::lround(old.sweep - delta * direction), 1l, 360l));
        arc.start = wrap(old.start + direction * (double(old.sweep) - arc.sweep));
        break;
    case Handle::End:
        arc.sweep = unsigned(std::clamp(std::lround(old.sweep + delta * direction), 1l, 360l));
        break;
    case Handle::Rotate: {
        auto gap = distance - old.radius * state.scale;
        if (std::abs(gap) * paper.w / d.base.width() > 2.)
            arc.inward = gap < 0;
        const auto old_mid = old.start + direction * .5 * old.sweep;
        arc.start = wrap(old_mid + delta - (arc.inward ? -1 : 1) * .5 * old.sweep);
        break;
    }
    }
    scene().invalidate(Canvas);
    if (e.type == ui::Input::Up) {
        auto next = state;
        cancel_helpers();
        if ((next.before == next.now && next.origin == next.centre) ||
            (origin.x == at.x && origin.y == at.y && std::abs(next.accumulated) < 1e-6))
            return true;
        auto params = decode_text_parameters(plane.specific);
        params.text_anchor = next.centre;
        auto raster = lettering::render(params, plane.common, d.base, project.encoding(), next.now);
        doc.set_text_layout(d.current_layer, layer.current_plane, encode_text_parameters(params), plane.common.name,
                            std::move(raster), next.now, tr("pattern.circle"));
        refresh();
    }
    return true;
}
void App::arc_options(Tool family, const ToolRecipe&, float w, float& y) {
    auto id = std::string(keys.current(family));
    auto* slot = keys.slot(id);
    if (!slot)
        return;
    auto& cfg = slot->options.process;
    auto& arc = cfg.view.arc;
    auto mutate = [this, id, family](auto fn) {
        if (helper_drag || dragging || gesture || keys.current(family) != id)
            return;
        auto* live = keys.edit_slot(id);
        if (!live || live->options.process.output != Output::CircularText)
            return;
        fn(live->options.process.view.arc);
        queue_input_settings();
        rebuild = true;
    };
    auto number = [&](ui::Id control, const char* title, int first, int last, unsigned TextArc::* member) {
        auto label_text = tr(title) + "   ";
        label(control, PropertyBody, {12, y, w, 24}, label_text + std::to_string(arc.*member), 12);
        slider(control + 1, PropertyBody, {12, y + 22, w, 25}, first, last, arc.*member,
               [this, mutate, member, control, label_text](double v) {
                   auto n = unsigned(std::lround(v));
                   mutate([&](auto& arc) { arc.*member = n; });
                   sync_text(control, label_text + std::to_string(n));
               });
        y += 50;
    };
    if (cfg.input == Form::Point)
        number(25946, "pattern.radius", 1, std::max(2048u, arc.radius), &TextArc::radius);
    number(25948, "pattern.start", 0, 359, &TextArc::start);
    number(25950, "pattern.sweep", 1, 360, &TextArc::sweep);
    button(
        25952, PropertyBody, {12, y, w, 32}, tr(arc.inward ? "pattern.inward" : "pattern.outward"),
        [mutate] { mutate([](TextArc& a) { a.inward = !a.inward; }); }, arc.inward);
    y += 36;
    button(
        25953, PropertyBody, {12, y, w, 32}, tr("pattern.justify"),
        [mutate] { mutate([](TextArc& a) { a.justify = !a.justify; }); }, arc.justify);
    y += 36;
    const char* tip = cfg.input == Form::Point ? "pattern.arcTap"
                      : cfg.input == Form::Box ? "pattern.arcBox"
                                               : "pattern.arcHint";
    label(25954, PropertyBody, {12, y, w, 38}, tr(tip), 12);
    y += 41;
}
}  // namespace retas::studio
