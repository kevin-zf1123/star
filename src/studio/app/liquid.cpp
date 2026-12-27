#include "app.hpp"
#include "studio_design.hpp"
#include "droplet_optics.hpp"
#include "tool_palette.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace retas::studio {
namespace {
using ui::Id;
using P = ui::Point;
using Box = ui::Rect;
using ui::Color;
using ui::Kind;
using ui::Widget;
using Edge = ui::DockEdge;
using namespace std::chrono_literals;
constexpr auto tau = std::numbers::pi_v<float> * 2;
constexpr auto hold = chrome::orb.hold, twice = chrome::orb.double_tap;
float distance(P a, P b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}
P center(Box box) {
    return {box.x + box.w * .5f, box.y + box.h * .5f};
}
Box circle(P p, float radius) {
    return {p.x - radius, p.y - radius, radius * 2, radius * 2};
}
bool hit(P p, Box b) {
    return distance(p, center(b)) <= b.w / 2;
}
float radius(Box safe, float requested) {
    const auto minimum = chrome::orb.minimum_radius;
    return std::clamp(requested, minimum, std::max(minimum, std::min(safe.w, safe.h) / 5));
}
P relative(Box safe, P p) {
    return {std::clamp((p.x - safe.x) / safe.w, 0.f, 1.f), std::clamp((p.y - safe.y) / safe.h, 0.f, 1.f)};
}
P offset(P mid, float radius, float angle) {
    return {mid.x + radius * std::cos(angle), mid.y + radius * std::sin(angle)};
}
P keep_inside(P p, Box area, float r) {
    return {std::clamp(p.x, area.x + r, std::max(area.x + r, area.x + area.w - r)),
            std::clamp(p.y, area.y + r, std::max(area.y + r, area.y + area.h - r))};
}
bool side(Edge edge) {
    return edge == Edge::Left || edge == Edge::Right;
}
void glass(App& app, ui::Painter& p, Box area, float corner, bool solid = false) {
    auto colors = ui::palette(app.scene().theme());
    auto tint = colors.panel;
    if (!solid && app.preferences_.placement != GlassPlacement::Off) {
        tint = app.appearance.glass_tint(app.scene().theme());
        auto g = droplet_glass(app.scene().glass(), corner);
        p.glass(area, tint, corner, g);
    } else
        p.box(area, tint, corner, colors.edge, 1);
    p.box(area, Color::rgb(0, 0), corner, chrome::orb.rim(app.scene().theme()), 1);
}
}  // namespace
P orb_point(Box safe, const OrbPlacement& orb) {
    return keep_inside({safe.x + orb.relative.x * safe.w, safe.y + orb.relative.y * safe.h}, safe,
                       radius(safe, orb.radius));
}
Box orb_bounds(Box safe, const OrbPlacement& orb) {
    return circle(orb_point(safe, orb), radius(safe, orb.radius));
}
Edge snap_edge(Box safe, P p) {
    const std::pair<float, Edge> edges[] = {{p.x - safe.x, Edge::Left},
                                            {safe.x + safe.w - p.x, Edge::Right},
                                            {p.y - safe.y, Edge::Above},
                                            {safe.y + safe.h - p.y, Edge::Below}};
    return std::ranges::min_element(edges, {}, [](const auto& e) { return e.first; })->second;
}
Box orb_timeline_bounds(Box safe, const OrbPlacement& o) {
    auto r = radius(safe, o.radius);
    const auto depth = o.panel_size.y;
    if (side(o.edge)) {
        const float w = depth > 0 ? std::min(safe.w, depth) : std::min(safe.w * .65f, std::max(190.f, 6.6f * r));
        return {o.edge == Edge::Left ? safe.x : safe.x + safe.w - w, safe.y, w, safe.h};
    }
    const float h = depth > 0 ? std::min(safe.h, depth) : std::min(safe.h * .65f, std::max(145.f, 5.f * r));
    return {safe.x, o.edge == Edge::Above ? safe.y : safe.y + safe.h - h, safe.w, h};
}
namespace {
// Keep the timeline on its edge. Only orthogonal strips shorten a
// later one. The floating layout handles the other views independently.
Box dock_strip(Box safe, const OrbPlacement& orb, std::span<const ui::EdgePanel> placed) {
    auto b = orb_timeline_bounds(safe, orb);
    for (const auto& item : placed) {
        auto avoid = item.bounds.inset(-6);
        if (b.clipped(avoid).empty())
            continue;
        if (side(item.edge) == side(orb.edge)) {
            if (item.edge != orb.edge)
                continue;
            if (orb.edge == Edge::Left)
                b.x = avoid.x + avoid.w;
            if (orb.edge == Edge::Right)
                b.x = avoid.x - b.w;
            if (orb.edge == Edge::Above)
                b.y = avoid.y + avoid.h;
            if (orb.edge == Edge::Below)
                b.y = avoid.y - b.h;
        } else if (side(item.edge)) {
            if (item.edge == Edge::Left) {
                auto shift = avoid.x + avoid.w - b.x;
                b.x += shift;
                b.w -= shift;
            } else
                b.w = avoid.x - b.x;
        } else {
            if (item.edge == Edge::Above) {
                auto shift = avoid.y + avoid.h - b.y;
                b.y += shift;
                b.h -= shift;
            } else
                b.h = avoid.y - b.y;
        }
    }
    return b.clipped(safe);
}
float ease(float x) {
    x = std::clamp(x, 0.f, 1.f);
    return x * x * (3 - 2 * x);
}
float heading(Box safe, P at, float r, float previous) {
    // A continuous wall-normal field avoids switching between four quadrants.
    auto force = [&](float pos, float lo, float length) {
        float a = pos - lo, b = length - a;
        auto near = [&](float d) { return ease((r * 5 - d) / (r * 4)); };
        return (b - a) / length + 1.7f * (near(a) - near(b));
    };
    float x = force(at.x, safe.x, safe.w), y = force(at.y, safe.y, safe.h);
    if (std::hypot(x, y) < 1e-5f)
        return previous;
    return previous + std::remainder(std::atan2(y, x) - previous, tau);
}
// Analytic solution of a damped spring. Frame rate changes do not change the
// settling time and no velocity discontinuity is introduced when pulling away.
void spring(float& position, float& velocity, float goal, float dt, float decay, float frequency) {
    if (dt <= 0)
        return;
    auto x = position - goal, v = (velocity + decay * x) / frequency;
    auto cos = std::cos(frequency * dt), sin = std::sin(frequency * dt), env = std::exp(-decay * dt);
    auto offset = x * cos + v * sin;
    position = goal + env * offset;
    velocity = env * (frequency * (v * cos - x * sin) - decay * offset);
    if (std::abs(position - goal) < .0001f && std::abs(velocity) < .001f) {
        position = goal;
        velocity = 0;
    }
}
}  // namespace
namespace {
// Outward normal of a snapped edge. A corner resolves to one side so its
// axial hover distance remains stable throughout the animation.
P wall_normal(Box safe, P at, float r) {
    const std::array<std::pair<float, P>, 4> edges{{{at.x - safe.x, {-1, 0}},
                                                    {safe.x + safe.w - at.x, {1, 0}},
                                                    {at.y - safe.y, {0, -1}},
                                                    {safe.y + safe.h - at.y, {0, 1}}}};
    auto [gap, n] = *std::ranges::min_element(edges, {}, [](const auto& e) { return e.first; });
    return gap <= r + 1.5f ? n : P{};
}
float edge_fold(App& a, Id view, DropPose& pose, const OrbPlacement& orb, Clock::time_point now) {
    auto& l = a.liquid;
    if (!l.fold_edges || view == l.recalled || l.flights.contains(view) || (l.contact && l.contact->view == view) ||
        (l.ring && l.ring->view == view) || (l.adjusting && l.adjusting->first == view))
        return 0;
    auto r = radius(l.free, orb.radius);
    auto at = orb_point(l.free, orb);
    auto n = wall_normal(l.free, at, r);
    if (n == P{})
        return 0;
    // Keep the owner out while crossing the gap, working in its panel, or
    // dragging a captured control beyond the bounds of the panel.
    if (auto it = l.panel_frames.find(view); it != l.panel_frames.end() && a.scene().contains(it->second)) {
        const auto frame = it->second;
        for (auto id = a.scene().captured(); id && a.scene().contains(id); id = a.scene().get(id).parent)
            if (id == frame)
                return 0;
        if (a.view_pointer && !a.pointer_surface && !a.scene().modal() && !a.gesture && !a.helper_drag &&
            a.scene().bounds(frame).contains(*a.view_pointer))
            pose.stay_out = now + 260ms;
    }
    if (now < pose.stay_out && !a.view_pointer)
        return 0;
    if (a.view_pointer && !a.pointer_surface && !a.scene().modal() && !a.gesture && !a.helper_drag) {
        auto p = *a.view_pointer;
        auto dx = p.x - at.x, dy = p.y - at.y;
        auto along = std::abs(dx * n.y - dy * n.x);
        auto inward = -(dx * n.x + dy * n.y);
        const auto axial = ease((3.1f * r - along) / (2.6f * r));
        auto near = ease((r * 1.55f - inward) / (1.48f * r));
        if (along < r && inward < .65f * r)
            pose.stay_out = now + 260ms;
        auto over = [&](Id id) {
            return a.scene().contains(id) && (a.scene().captured() == id || a.scene().bounds(id).contains(p));
        };
        if (auto i = l.satellites.find(view);
            i != l.satellites.end() && pose.submerged < .28f && std::ranges::any_of(i->second, over))
            pose.stay_out = now + 240ms;
        if (auto i = l.arc_locks.find(view); i != l.arc_locks.end() && pose.submerged < .28f && over(i->second))
            pose.stay_out = now + 240ms;
        if (auto i = l.arcs.find(view); i != l.arcs.end() && pose.submerged < .28f && a.scene().contains(i->second) &&
                                        (a.scene().captured() == i->second || a.scene().hit(p) == i->second))
            pose.stay_out = now + 240ms;
        if (now < pose.stay_out)
            return 0;
        return 1 - axial * near;
    }
    return 1;
}
std::uint64_t contact_time(const ui::Event& e) {
    return e.time_ns ? e.time_ns
                     : std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
}
}  // namespace

bool App::edge_contact(const ui::Event& event) {
    using enum ui::Input;
    auto& l = liquid;
    if (!panels.layout.liquid || home.visible || !l.fold_edges || event.type == WindowBlur) {
        l.recalled = 0;
        l.reveal_contact.reset();
        return false;
    }
    const auto source = std::pair{event.device, event.pointer};
    if (l.reveal_contact == source && event.type != Down) {
        if (event.type == Up || event.type == Cancel || event.type == ProximityOut)
            l.reveal_contact.reset();
        return true;
    }
    if (event.type != Down || event.surface || scene().modal() || scene().popup() || l.ring || dialog ||
        (event.device == ui::Device::Touch && !scene().touch_enabled()))
        return false;
    const auto target = scene().hit(event.position);
    if (l.recalled) {
        const auto view = l.recalled;
        if (l.panel_frames.contains(view)) {
            for (auto parent = target; parent; parent = scene().get(parent).parent)
                if (parent == l.panel_frames.at(view))
                    return false;
        }
        if ((l.handles.contains(view) && l.handles.at(view) == target) ||
            (l.arcs.contains(view) && l.arcs.at(view) == target) ||
            (l.arc_locks.contains(view) && l.arc_locks.at(view) == target) ||
            (l.satellites.contains(view) &&
             std::ranges::find(l.satellites.at(view), target) != l.satellites.at(view).end()))
            return false;
        l.recalled = 0;
        rebuild = true;
    }
    if (gesture || helper_drag || scene().captured() || l.reveal_contact ||
        (event.device != ui::Device::Touch && event.device != ui::Device::Pen && event.device != ui::Device::Eraser))
        return false;
    // A folded cap exposes only a few points of glass. Give direct contacts
    // a finger-sized strip at the wall, without stealing a panel control.
    float nearest = std::numeric_limits<float>::max();
    for (auto [view, widget] : l.handles) {
        if (!l.poses.contains(view) || !scene().contains(widget) || (target && target != Canvas && target != widget))
            continue;
        const auto& pose = l.poses.at(view);
        if (pose.submerged < .25f)
            continue;
        const auto n = wall_normal(l.free, pose.anchor, pose.radius);
        if (n == P{})
            continue;
        const auto p = event.position;
        const float along = std::abs((p.x - pose.anchor.x) * n.y - (p.y - pose.anchor.y) * n.x);
        const float depth = n.x < 0   ? p.x - l.walls.x
                            : n.x > 0 ? l.walls.x + l.walls.w - p.x
                            : n.y < 0 ? p.y - l.walls.y
                                      : l.walls.y + l.walls.h - p.y;
        if (depth >= 0 && depth <= 24 && along < std::max(24.f, pose.radius) && along < nearest) {
            nearest = along;
            l.recalled = view;
        }
    }
    if (!l.recalled)
        return false;
    l.tap.reset();
    l.reveal_contact = source;
    rebuild = true;
    scene().invalidate(l.handles.at(l.recalled));
    return true;
}
void OrbContact::sample(const ui::Event& e) {
    auto t = contact_time(e);
    if (t > sample_ns) {
        const float dt = float(t - sample_ns) * 1.e-9f;
        if (dt > .11f)
            release_velocity = {};
        else if (dt > .00049f) {
            const float k = 1 - std::exp(-dt / .034f);
            release_velocity.x = std::lerp(release_velocity.x, (e.position.x - position.x) / dt, k);
            release_velocity.y = std::lerp(release_velocity.y, (e.position.y - position.y) / dt, k);
        }
        sample_ns = t;
    }
    position = e.position;
}
namespace {
// Use the direction of the obstruction, independent of the direction in
// which the user dragged the orb. The saved home and nominal size stay put.
P orb_compression(App& app, Id view, const OrbPlacement& o) {
    const auto& ui = app.liquid;
    const auto free = ui.free;
    if (o.pager() || free.empty() || (ui.contact && ui.contact->view == view && ui.contact->resize))
        return {};
    const auto at = orb_point(free, o);
    const auto rad = radius(free, o.radius);
    float strongest = 0;
    P result{};
    auto contact = [&](float dx, float dy, float weight) {
        if (weight <= strongest)
            return;
        const auto dist = std::hypot(dx, dy);
        if (dist < .01f)
            return;
        strongest = weight;
        result = {dx * weight / dist, dy * weight / dist};
    };
    if (auto shift = ui.displaced.find(view); shift != ui.displaced.end()) {
        const auto d = shift->second;
        contact(-d.x, -d.y, .16f * ease(std::hypot(d.x, d.y) / rad));
    }
    auto press = [&](Box box) {
        const auto x = std::clamp(at.x, box.x, box.x + box.w) - at.x;
        const auto y = std::clamp(at.y, box.y, box.y + box.h) - at.y;
        const auto depth = (rad + 10.f - std::hypot(x, y)) / (rad * .8f);
        if (!x && !y)
            contact(center(box).x - at.x, center(box).y - at.y, .32f);
        else
            contact(x, y, .33f * ease(depth));
    };
    for (const auto& [id, node] : ui.panel_frames)
        if (id != view && app.scene().contains(node))
            press(app.scene().bounds(node));
    return result;
}
}  // namespace
bool DropPose::advance(Clock::time_point now, Box safe, Box walls, const OrbPlacement& orb, bool immediate,
                       float fold) {
    const auto at = orb_point(safe, orb);
    const float r = std::clamp(orb.radius, 22.f, std::max(22.f, std::min(safe.w, safe.h) / 5));
    const float target = heading(safe, at, r, direction);
    auto press = [&](float low, float high, float before, float after) {
        const float reach = r * .82f;
        return (r * .37f + after) * ease((r + reach - high) / reach) -
               (r * .37f + before) * ease((r + reach - low) / reach);
    };
    P next{press(at.x - safe.x, safe.x + safe.w - at.x, safe.x - walls.x, walls.x + walls.w - safe.x - safe.w),
           press(at.y - safe.y, safe.y + safe.h - at.y, safe.y - walls.y, walls.y + walls.h - safe.y - safe.h)};
    const auto first = last == Clock::time_point{};
    float dt = std::max(0.f, std::chrono::duration<float>(now - last).count());
    auto prev = adhesion;
    auto old = direction;
    const auto prior_fold = submerged;
    const auto prior_squeeze = squeeze;
    const auto normal = wall_normal(safe, at, r);
    if (normal == P{})
        fold = 0;
    last = now;
    if (first || immediate) {
        direction = target;
        adhesion = next;
        velocity = {};
        turn = 0;
        submerged = fold;
        squeeze = pressure;
        recoil = {};
        sink_speed = 0;
    } else {
        spring(submerged, sink_speed, fold, dt, 22, 16);
        spring(squeeze.x, recoil.x, pressure.x, dt, 24, 19);
        spring(squeeze.y, recoil.y, pressure.y, dt, 24, 19);
        spring(direction, turn, target, dt, 25, 10);
        spring(adhesion.x, velocity.x, next.x, dt, 21, 20);
        spring(adhesion.y, velocity.y, next.y, dt, 21, 20);
    }
    // At 98% travel the eased cap is within a fraction of a point of the
    // rim. Keep the last panel state between the two ends of the stroke.
    if (normal == P{} || submerged <= .10f)
        panel_tucked = false;
    else if (submerged >= .98f && fold >= .98f)
        panel_tucked = true;
    if (!first && prior_squeeze == squeeze && prior_fold == submerged && prev.x == adhesion.x && prev.y == adhesion.y &&
        old == direction && at.x == anchor.x && at.y == anchor.y && r == radius && outer == walls)
        return false;
    radius = r;
    outer = walls;
    reshape(at, safe);
    return true;
}
void DropPose::reshape(P at, Box safe) {
    anchor = at;
    const auto r = radius;
    const auto walls = outer;
    const auto normal = wall_normal(safe, at, r);
    // Only a cap that touches a wall may spread along it. This prevents
    // a disconnected sliver appearing ahead of a fast throw.
    contour = ui::droplet(at, r, walls, adhesion, 0);
    auto& cap = contour.circles.front();
    auto spread = [r](float d, float cap_radius) { return 1.16f * r * ease((cap_radius - d) / (.48f * r)); };
    P contact{spread(std::min(cap.center.x - walls.x, walls.x + walls.w - cap.center.x), cap.radius),
              spread(std::min(cap.center.y - walls.y, walls.y + walls.h - cap.center.y), cap.radius)};
    const auto f = ease(submerged);
    if (normal != P{} && f > 0.f) {
        const auto edge = normal.x < 0   ? walls.x
                          : normal.x > 0 ? walls.x + walls.w
                          : normal.y < 0 ? walls.y
                                         : walls.y + walls.h;
        const auto depth = normal.x ? normal.x * (edge - cap.center.x) : normal.y * (edge - cap.center.y);
        const auto extent = std::lerp(depth + cap.radius, std::max(3.5f, .115f * r), f);
        cap.radius = std::lerp(cap.radius, 1.78f * r, f);
        const float shift = depth + cap.radius - extent;
        cap.center.x += normal.x * shift;
        cap.center.y += normal.y * shift;
        contact.x = std::lerp(contact.x, normal.x ? .29f * r : 0.f, f);
        contact.y = std::lerp(contact.y, normal.y ? .29f * r : 0.f, f);
    }
    const float size = std::hypot(squeeze.x, squeeze.y);
    const float strength = (1.f - f) * std::min(1.f, .39f / std::max(.001f, size));
    if (contact != P{} || size > .0001f) {
        contour.contact = ui::LiquidContact{contact, {squeeze.x * strength, squeeze.y * strength}};
        contour.curvature = std::min(.48f * r, std::min(contact.x, contact.y));
    }
}
std::vector<Box> satellite_bounds(Box safe, const OrbPlacement& o, std::size_t count, std::optional<float> direction,
                                  const StudioLayout* workspace, const LiquidUI* live, Id owner) {
    std::vector<Box> result;
    if (!count)
        return result;
    auto origin = orb_point(safe, o);
    const float r = radius(safe, o.radius);
    const float small = std::clamp(r * .60f, 22.f, 27.f);
    // Reserve enough arc for the visible satellites, even at a corner.
    float radial = std::max(r + small + 9, 1.5f * (2 * small + 4));
    if (count > 1)
        radial = std::max(radial, (small + 2) / std::sin(tau / (8 * float(count - 1))));
    const float start = direction.value_or(heading(safe, origin, r, 0));
    const auto nominal = radial;
    if (workspace) {
        // Panel avoidance asks for the undisturbed footprint (owner == 0).
        // Live fans, hit tests and pen arcs instead share the solved centres
        // and the facing extent of each neighbour's current contour.
        for (unsigned pass = 0; pass < (owner ? 4u : 1u); ++pass) {
            float relaxed = radial;
            const auto spacing = 2 * std::asin((small + 2) / radial);
            for (const auto& [id, other] : workspace->orbs) {
                if (id == owner || &other == &o || id == workspace->standard_pager || other.pager() || other.attached ||
                    (live && live->tucked(id)))
                    continue;
                const DropPose* peer = nullptr;
                if (live && owner) {
                    auto it = live->poses.find(id);
                    if (it == live->poses.end() || !it->second.contour.count)
                        continue;
                    peer = &it->second;
                }
                const auto obstacle = peer ? peer->anchor : orb_point(safe, other);
                for (size_t i = 0; i < count; ++i) {
                    auto at = offset(origin, radial, start + (float(i) - float(count - 1) * .5f) * spacing);
                    auto reach =
                        peer ? drop_reach(*peer, {at.x - obstacle.x, at.y - obstacle.y}) : radius(safe, other.radius);
                    auto clearance = small + reach + 5;
                    auto gap = distance(at, obstacle) - clearance;
                    if (gap >= small || (pass && gap >= -1))
                        continue;
                    auto amount = ease(1 - gap / small);
                    relaxed = std::max(relaxed, std::lerp(radial, distance(origin, obstacle) + clearance, amount));
                }
            }
            if (relaxed <= radial + .01f)
                break;
            radial = relaxed;
        }
    }
    auto fits = [&](P at) {
        for (auto& other : result)
            if (distance(center(other), at) < 2 * small + 1)
                return false;
        if (owner && workspace && live)
            for (auto& [id, peer] : live->poses) {
                if (!peer.contour.count || id == workspace->standard_pager || !workspace->orbs.contains(id) ||
                    workspace->orbs.at(id).pager() || live->tucked(id))
                    continue;
                if (!peer.contour.bounds().inset(-small - 2).contains(at))
                    continue;
                const P toward{at.x - peer.anchor.x, at.y - peer.anchor.y};
                if (distance(at, peer.anchor) < small + drop_reach(peer, toward) + 2)
                    return false;
            }
        return true;
    };
    auto fan = [&](float angle, float arm, bool validate) {
        result.clear();
        const float step = 2 * std::asin((small + 2) / arm);
        for (size_t i = 0; i < count; ++i) {
            auto relative = float(i) - float(count - 1) * .5f;
            const auto at = keep_inside(offset(origin, arm, angle + relative * step), safe, small);
            if (validate && !fits(at))
                return false;
            result.push_back(circle(at, small));
        }
        return true;
    };
    if (fan(start, radial, owner && live))
        return result;
    // Extending a fan beyond a wall can clamp it straight back onto the
    // obstruction. Check final screen-space circles. Rotate the whole fan
    // before considering individual slots so the ordering stays legible.
    for (unsigned i = 0; i <= 48; ++i) {
        const auto turn = (i % 2 ? 1.f : -1.f) * float((i + 1) / 2) * tau / 48;
        for (float arm : {nominal, nominal + small, nominal + 2 * small})
            if (fan(start + turn, arm, true))
                return result;
    }
    result.clear();
    const auto step = 2 * std::asin((small + 2) / nominal);
    for (size_t i = 0; i < count; ++i) {
        const float angle = start + (float(i) - float(count - 1) * .5f) * step;
        auto target = keep_inside(offset(origin, nominal, angle), safe, small);
        P best = target;
        float score = std::numeric_limits<float>::infinity();
        for (unsigned ring = 0; ring < 8; ++ring)
            for (unsigned arc = 0; arc < 48; ++arc) {
                auto trial =
                    keep_inside(offset(origin, nominal + ring * small, angle + float(arc) * tau / 48), safe, small);
                auto cost = distance(trial, target);
                if (cost < score && fits(trial)) {
                    score = cost;
                    best = trial;
                }
            }
        result.push_back(circle(best, small));
    }
    return result;
}
void App::set_compact(bool enabled, bool animate) {
    liquid.reveal.reset();
    if (enabled != panels.layout.liquid && animate && !preferences_.liquid.reduce_motion && window && !home.visible &&
        !scene().modal() && !scene().popup() && !gesture) {
        // Retain only drawing commands and their shared textures. Reading the
        // rendered screen back from the GPU would stall the first swipe frame.
        scene().invalidate_surface(0);
        liquid.reveal.emplace().previous = scene().paint(window->scale());
    }
    cancel();
    panels.layout.liquid = enabled;
    if (enabled)
        panels.layout.seed_orbs();
    panels.manager = hide_panels = liquid.menu = liquid.settings = false;
    liquid.modifiers = {};
    liquid.wheels.clear();
    liquid.floating.clear();
    liquid.flights.clear();
    liquid.fold_edges = false;
    liquid.recalled = 0;
    liquid.reveal_contact.reset();
    liquid.displaced.clear();
    liquid.pages = {};
    liquid.windows.clear();
    liquid.strips.clear();
    liquid.window_tick = {};
    liquid.resizing = 0;
    color_sweep.reset();
    liquid.picking = false;
    panels.menu_view = 0;
    liquid.ring.reset();
    liquid.tap.reset();
    liquid.contact.reset();
    panels.changed = rebuild = true;
}
void App::reveal_workspace(ui::Frame& frame) {
    if (!liquid.reveal)
        return;
    auto& motion = *liquid.reveal;
    const auto area = frame.viewport;
    if (area != motion.previous.viewport || frame.scale != motion.previous.scale || home.visible || scene().modal() ||
        preferences_.liquid.reduce_motion) {
        liquid.reveal.reset();
        return;
    }
    if (motion.start == Clock::time_point{})
        motion.start = Clock::now();
    // Reveal the new workspace in the direction of the swipe. Draw the two
    // disjoint viewport sections at native resolution, including glass panels.
    const float height = std::round(area.h * motion.progress * frame.scale) / frame.scale;
    const bool down = panels.layout.liquid;
    const Box current{area.x, down ? area.y : area.y + area.h - height, area.w, height};
    const Box old{area.x, down ? area.y + height : area.y, area.w, area.h - height};
    for (auto& draw : frame.draws)
        draw.clip = draw.clip.clipped(current);
    std::erase_if(frame.draws, [](const auto& draw) { return draw.clip.empty(); });
    for (const auto& draw : motion.previous.draws) {
        auto clip = draw.clip.clipped(old);
        if (!clip.empty()) {
            frame.draws.push_back(draw);
            frame.draws.back().clip = clip;
        }
    }
    const float edge = down ? old.y : current.y;
    ui::Painter shade(frame, old);
    for (int i = 0; i < 8; ++i)
        shade.box({area.x, edge + (down ? i : -1 - i), area.w, 1}, Color::rgb(0, .025f * (8 - i)));
}
void App::toggle_top_menu() {
    if (!panels.layout.liquid) {
        open_workspace();
        return;
    }
    liquid.tap.reset();
    liquid.contact.reset();
    liquid.ring.reset();
    liquid.menu = !liquid.menu;
    liquid.recalled = 0;
    liquid.reveal_contact.reset();
    liquid.fold_edges = !liquid.menu;
    const auto now = Clock::now();
    for (auto& [_, pose] : liquid.poses) {
        pose.stay_out = {};
        // Start at the toggle, even after a long interval between UI frames.
        if (pose.last != Clock::time_point{})
            pose.last = now;
    }
    refresh_modifier_pad(true);
    rebuild = true;
}
void App::place_orb(Panel type, P point, Id source) {
    auto& desk = panels.layout;
    OrbPlacement orb;
    orb.radius = type == Panel::Tools ? 36 : 29;
    orb.relative = relative(liquid.safe, point);
    orb.edge = snap_edge(liquid.safe, point);
    auto id = desk.orb(type, orb, source);
    liquid.active = id;
    panels.changed = rebuild = true;
}
namespace {
OrbPlacement panel_adjusted(const App& app, Id view) {
    const auto& liquid = app.liquid;
    auto result = app.panels.layout.orbs.at(view);
    if (auto flight = liquid.flights.find(view); flight != liquid.flights.end()) {
        result.relative = flight->second.current;
        return result;
    }
    if (auto it = liquid.displaced.find(view); it != liquid.displaced.end() && it->second != P{}) {
        auto p = orb_point(liquid.free, result);
        result.relative = relative(liquid.free, {p.x + it->second.x, p.y + it->second.y});
    }
    return result;
}
}  // namespace
OrbPlacement App::displayed_orb(Id view) const {
    auto orb = panel_adjusted(*this, view);
    auto it = liquid.poses.find(view);
    if (it != liquid.poses.end() && it->second.deflection != P{} && !liquid.free.empty()) {
        const auto shift = it->second.deflection;
        const auto at = orb_point(liquid.free, orb);
        orb.relative = relative(liquid.free, {at.x + shift.x, at.y + shift.y});
    }
    return orb;
}
Id App::add_quick_orb(OrbRole role, P at, Id parent) {
    if ((role == OrbRole::LightPager || role == OrbRole::TrackPager) && parent) {
        auto& orbs = panels.layout.orbs;
        orbs.at(parent).open = false;
        for (auto& [id, orb] : orbs)
            if (orb.attached == parent && orb.role == role) {
                if (!orb.open)
                    orb.panel_size = panels.layout.compact_pager_size;
                orb.open = true;
                liquid.active = id;
                panels.changed = rebuild = true;
                return id;
            }
    }
    const bool pages = role == OrbRole::TrackPager || role == OrbRole::LightPager;
    place_orb(pages ? Panel::Timing : Panel::Commands, at);
    auto id = liquid.active;
    auto& item = panels.layout.orbs.at(id);
    item.role = role;
    item.radius = pages ? 32.f : role == OrbRole::Modifiers ? 30.f : 26.f;
    item.open = pages;
    if (pages)
        item.panel_size = panels.layout.compact_pager_size;
    item.attached = parent;
    if (role == OrbRole::TrackPager && parent)
        item.pager_vertical = panels.layout.panels.at(parent).vertical;
    if (parent)
        liquid.floating.reparent(id, parent);
    return id;
}
// Hit the orb where it is actually displayed. A finger holding the left
// end of a wide grip can be well over 100 points from the strip centre.
Id App::pager_snap(Id source, P pointer, Box body) {
    float best = std::numeric_limits<float>::max();
    Id nearest{};
    for (const auto& [id, control] : liquid.handles) {
        if (id == source || !scene().contains(control))
            continue;
        auto& desk = panels.layout;
        auto found = desk.orbs.find(id);
        if (found == desk.orbs.end() || found->second.pager())
            continue;
        const auto kind = desk.panels.at(id).kind;
        if (kind != Panel::Timing && kind != Panel::LightTable)
            continue;
        const auto bounds = scene().bounds(control);
        if (bounds.empty())
            continue;
        const auto at = center(bounds);
        const auto radius = std::min(bounds.w, bounds.h) * .5f;
        const float keep = id == liquid.pages.snap_target ? 16.f : 0.f;
        const auto tip = distance(at, pointer);
        const auto direct = tip <= radius + 24 + keep;
        float score = tip;
        if (!direct) {
            if (body.empty())
                continue;
            // Distance to a rounded rectangle, including the corner arcs.
            const float r = std::min({18.f, body.w * .5f, body.h * .5f});
            const auto gap = distance(at, {std::clamp(at.x, body.x + r, body.x + body.w - r),
                                           std::clamp(at.y, body.y + r, body.y + body.h - r)}) -
                             r - radius;
            if (gap > 10 + keep)
                continue;
            score = 1000 + gap + tip * .06f;
        }
        score -= keep * .5f;
        if (score < best) {
            best = score;
            nearest = id;
        }
    }
    return nearest;
}
void App::show_pager_snap(Id target) {
    auto& active = liquid.pages.snap_target;
    if (target == active)
        return;
    auto redraw = [this](Id view) {
        auto it = liquid.handles.find(view);
        if (it != liquid.handles.end() && scene().contains(it->second))
            scene().invalidate(it->second);
    };
    redraw(active);
    active = target;
    redraw(active);
}
Id App::finish_timing_drag(Id view, P at, bool vertical, std::optional<Id> chosen) {
    auto& desk = panels.layout;
    auto& o = desk.orbs.at(view);
    auto parent = chosen ? *chosen : pager_snap(view, at, {});
    show_pager_snap(0);
    if (!desk.orbs.contains(parent) || parent == view || desk.orbs.at(parent).pager())
        parent = 0;
    auto safe = liquid.free;
    const float gap = std::min({at.x - safe.x, at.y - safe.y, safe.x + safe.w - at.x, safe.y + safe.h - at.y});
    const auto role =
        parent ? (desk.panels.at(parent).kind == Panel::LightTable ? OrbRole::LightPager : OrbRole::TrackPager)
               : (o.pager() ? o.role : OrbRole::TrackPager);
    if (!o.pager()) {
        if (!parent && gap <= 2 * o.radius) {
            o.relative = relative(safe, keep_inside(at, safe, o.radius));
            o.edge = snap_edge(safe, at);
            desk.panels.at(view).vertical = side(o.edge);
            o.open = true;
            liquid.active = view;
            panels.changed = rebuild = true;
            return view;
        }
        // Pull a separate flipper out of the timeline. Preserve the timeline
        // button as an attachment site and leave its own panel settings intact.
        o.open = false;
        const auto child = add_quick_orb(role, at, parent);
        desk.orbs.at(child).pager_vertical = vertical;
        if (parent)
            message(tr(role == OrbRole::LightPager ? "pager.attach" : "pager.attach_track"));
        return child;
    }
    if (parent) {
        // A parent has one parking place. Reuse it without stacking two
        // identical controls or creating another orb on collapse.
        std::vector<Id> previous;
        for (const auto& [other, item] : desk.orbs)
            if (other != view && item.attached == parent)
                previous.push_back(other);
        for (auto other : previous) {
            liquid.floating.forget(other);
            desk.close(other);
        }
        desk.orbs.at(parent).open = false;
    }
    liquid.floating.reparent(view, parent);
    if (parent && parent != o.attached)
        message(tr(role == OrbRole::LightPager ? "pager.attach" : "pager.attach_track"));
    o.attached = parent;
    o.role = role;
    o.relative = relative(safe, keep_inside(at, safe, o.radius));
    o.edge = snap_edge(safe, at);
    o.pager_vertical = vertical;
    o.open = true;
    liquid.active = view;
    panels.changed = rebuild = true;
    return view;
}
void App::switch_pager(Id view) {
    auto& desk = panels.layout;
    if (!desk.orbs.contains(view) || !desk.orbs.at(view).pager() || liquid.pages.drag)
        return;
    auto& orb = desk.orbs.at(view);
    auto at = center(pager_bounds(view));
    orb.relative = relative(liquid.free, at);
    orb.attached = 0;
    orb.role = orb.role == OrbRole::LightPager ? OrbRole::TrackPager : OrbRole::LightPager;
    liquid.floating.forget(view);
    liquid.displaced[view] = {};
    liquid.pages.slides.erase(view);
    liquid.active = view;
    panels.changed = rebuild = true;
}
void App::toggle_tool(int direction) {
    const auto& set = preferences_.liquid;
    std::vector<std::pair<Tool, std::string>> choices;
    if (set.subtools) {
        auto append = [&](const Subtool& slot) {
            if (slot.selectable())
                choices.emplace_back(slot.tool, slot.id);
        };
        if (set.presets.empty())
            for (auto& item : keys.subtools)
                append(item);
        else
            for (auto& id : set.presets)
                if (auto* slot = keys.slot(id))
                    append(*slot);
    } else {
        const bool has_ink = std::ranges::find(set.tools, tool_code(Tool::Ink)) != set.tools.end();
        for (const auto& name : set.tools) {
            auto tool = native_tool(name);
            if (!tool)
                continue;
            // The default Pen entry means the last brush of the unified
            // group. Explicit Ink and subtool bindings remain exact.
            if (*tool == Tool::Pen && !has_ink)
                tool = last_brush();
            if (tool_choice(*tool))
                choices.emplace_back(*tool, "");
        }
    }
    if (choices.empty()) {
        message(tr("liquid.empty"));
        return;
    }
    auto found = std::ranges::find_if(choices, [&](const auto& entry) {
        return entry.first == options.tool && (entry.second.empty() || keys.current(options.tool) == entry.second);
    });
    std::size_t index =
        found == choices.end()
            ? 0
            : (std::size_t(found - choices.begin()) + (direction > 0 ? 1 : choices.size() - 1)) % choices.size();
    choose_tool(choices[index].first, choices[index].second);
}
void App::orb_action(Id view, int direction) {
    auto& desk = panels.layout;
    if (!desk.orbs.contains(view))
        return;
    auto& orb = desk.orbs.at(view);
    auto type = desk.panels.at(view).kind;
    if (orb.role == OrbRole::Modifiers) {
        if (!gesture && !helper_drag && !opening.valid()) {
            refresh_modifier_pad(true);
            open_shortcuts(true);
        }
        return;
    }
    if (orb.role == OrbRole::Draft) {
        quick_draft(frame);
        return;
    }
    if (orb.role == OrbRole::ColorPick) {
        toggle_auto_pick();
        return;
    }
    if (orb.role == OrbRole::Playback) {
        if (motion)
            leave_motion();
        else
            motion_toggle();
        return;
    }
    if (orb.role == OrbRole::LightPager) {
        orb.open = true;
        liquid.active = view;
        panels.changed = rebuild = true;
        return;
    }
    if (type == Panel::Tools) {
        if (orb.tool_group.empty() && orb_family(view).tag == tool_family(options.tool).tag)
            toggle_tool(direction);
        else
            choose_orb_member(view, orb_member(orb_family(view)));
    } else if (type == Panel::Timing) {
        if (!orb.open)
            orb.edge = snap_edge(liquid.safe, orb_point(liquid.safe, orb));
        orb.open = !orb.open;
        desk.panels.at(view).vertical = side(orb.edge);
    } else if (type == Panel::Commands)
        toggle_top_menu();
    else if (type == Panel::Wheel)
        show_ring(view, orb_point(liquid.free, orb), RingKind::Color);
    else {
        orb.open = !orb.open;
        if (orb.open)
            liquid.active = view;
    }
    panels.changed = rebuild = true;
}
void App::position_drops(Clock::time_point now, std::span<const Id> layout_order, std::span<const Id> landed) {
    const auto free = liquid.free;
    if (free.empty())
        return;
    const bool building = !layout_order.empty();
    auto& desk = panels.layout;
    const bool instant = preferences_.liquid.reduce_motion;
    const auto dt = liquid.drop_tick == Clock::time_point{}
                        ? 0.f
                        : std::max(0.f, std::chrono::duration<float>(now - liquid.drop_tick).count());
    liquid.drop_tick = now;
    std::vector<DropBody> drops;
    std::vector<std::pair<ui::Contour, float>> before;
    drops.reserve(building ? layout_order.size() : liquid.handles.size());
    bool unchanged = !building && landed.empty();
    auto prepare = [&](Id view) {
        auto item = desk.orbs.find(view);
        if (item == desk.orbs.end() || item->second.pager() || view == desk.standard_pager)
            return;
        auto& pose = liquid.poses[view];
        const bool held = liquid.contact && liquid.contact->view == view;
        const bool moving = held && liquid.contact->moved;
        const bool flying = liquid.flights.contains(view) || std::ranges::find(landed, view) != landed.end();
        if (!building && !held) {
            const auto panel_dt = std::max(0.f, std::chrono::duration<float>(now - pose.last).count());
            liquid.displaced[view] = liquid.floating.advance(view, panel_dt, instant);
        }
        const auto base = panel_adjusted(*this, view);
        const auto home = orb_point(free, base);
        const auto r = radius(free, base.radius);
        const bool rim = liquid.fold_edges && wall_normal(free, home, r) != P{} && !moving && !flying;
        const auto previous = pose.contour.count ? pose.anchor : home;
        P shift = pose.deflection;
        if (held && !moving)
            shift = {previous.x - home.x, previous.y - home.y};
        else if (instant || moving || flying)
            shift = {};
        if (rim) {
            const auto normal = wall_normal(free, home, r);
            if (normal.x)
                shift.x = 0;
            else
                shift.y = 0;
        }
        const auto at = keep_inside({home.x + shift.x, home.y + shift.y}, free, r);
        auto displayed = base;
        displayed.relative = relative(free, at);
        const unsigned priority = held ? 3u : flying ? 2u : view == liquid.driver ? 1u : 0u;
        DropInput next{home,
                       orb_compression(*this, view, displayed),
                       r,
                       edge_fold(*this, view, pose, displayed, now),
                       priority,
                       rim,
                       held && liquid.contact->resize,
                       instant};
        if (next != pose.input || pose.outer != liquid.walls || flying)
            unchanged = false;
        pose.input = next;
        drops.push_back({view, pose, home, previous, at, priority, rim});
    };
    if (building)
        for (auto view : layout_order)
            prepare(view);
    else
        for (auto& [view, widget] : liquid.handles)
            if (scene().contains(widget))
                prepare(view);

    // Compare external inputs, not the nonzero deflection of a resting pair.
    // A motionless group needs neither another projection nor invalidation.
    if (unchanged && liquid.settled_frames >= 4) {
        for (auto& body : drops)
            body.pose.last = now;
        return;
    }
    if (!unchanged)
        liquid.settled_frames = 0;
    if (!building)
        before.reserve(drops.size());
    for (auto& body : drops) {
        auto& pose = body.pose;
        if (!building)
            before.emplace_back(pose.contour, pose.direction);
        pose.pressure = pose.input.pressure;
        pose.deflection = {body.position.x - body.home.x, body.position.y - body.home.y};
        if (instant || body.priority >= 2)
            pose.return_speed = {};
        if (body.constrained) {
            if (wall_normal(free, body.home, pose.input.radius).x)
                pose.return_speed.x = 0;
            else
                pose.return_speed.y = 0;
        }
    }
    // The unconstrained distance measures sustained load. Using the solved
    // distance alone would release compression as soon as a pair separated.
    for (size_t i = 0; i < drops.size(); ++i)
        for (size_t j = 0; j < i; ++j) {
            auto& a = drops[i];
            auto& b = drops[j];
            auto x = a.position, y = b.position;
            const auto ar = a.pose.input.radius, br = b.pose.input.radius;
            auto d = distance(x, y);
            const auto proximity = std::min(d, distance(a.home, b.home));
            if (proximity >= ar + br + 6 || a.pose.submerged > .65f || b.pose.submerged > .65f)
                continue;
            if (d < .01f) {
                x = a.previous;
                y = b.previous;
                d = distance(x, y);
            }
            const P normal = d < .01f ? P{1, 0} : P{(y.x - x.x) / d, (y.y - x.y) / d};
            auto apply = [&](DropPose& pose, float r, float side) {
                if (pose.input.sizing)
                    return;
                const auto amount = .27f * ease((ar + br + 6 - proximity) / (.90f * r));
                if (amount > std::hypot(pose.pressure.x, pose.pressure.y))
                    pose.pressure = {side * amount * normal.x, side * amount * normal.y};
            };
            apply(a.pose, ar, 1);
            apply(b.pose, br, -1);
        }
    unsigned steps = 1;
    for (auto& body : drops) {
        auto& pose = body.pose;
        auto o = displayed_orb(body.id);
        const auto tucked = pose.panel_tucked;
        pose.advance(now, free, liquid.walls, o, instant || pose.input.sizing, pose.input.fold);
        if (tucked != pose.panel_tucked && (o.open || std::ranges::any_of(desk.orbs, [&](const auto& item) {
                                                return item.second.open && item.second.attached == body.id;
                                            })))
            rebuild = true;
        if (!building && !instant && body.priority >= 2)
            steps = std::max(steps,
                             unsigned(std::clamp(std::ceil(distance(body.previous, pose.anchor) / 12.f), 1.f, 64.f)));
        if (!instant && body.priority < 2 && (pose.deflection != P{} || pose.return_speed != P{}))
            steps = std::max(steps, unsigned(std::clamp(std::ceil(dt * 100), 1.f, 100.f)));
    }
    // A delayed pointer sample or a quick fling can span several diameters.
    // Sweep the driven centre, leaving other homes and the animation clock alone.
    const float interval = std::min(dt, 1.f) / steps;
    for (unsigned i = 1; i <= steps; ++i) {
        for (auto& body : drops) {
            auto& pose = body.pose;
            auto at = pose.anchor;
            if (body.priority >= 2) {
                if (steps > 1 && (!liquid.contact || liquid.contact->view != body.id || liquid.contact->moved)) {
                    const auto t = float(i) / steps;
                    at = {std::lerp(body.previous.x, body.home.x, t), std::lerp(body.previous.y, body.home.y, t)};
                }
            } else if (!instant && (pose.deflection != P{} || pose.return_speed != P{})) {
                // Apply constraints between spring steps, including after a
                // missed frame. An occupied home must not pull a neighbour
                // through the pointer and reverse the contact normal.
                spring(pose.deflection.x, pose.return_speed.x, 0, interval, 16, 15);
                spring(pose.deflection.y, pose.return_speed.y, 0, interval, 16, 15);
                at = keep_inside({body.home.x + pose.deflection.x, body.home.y + pose.deflection.y}, free, pose.radius);
                pose.deflection = {at.x - body.home.x, at.y - body.home.y};
            }
            if (at != pose.anchor)
                pose.reshape(at, free);
        }
        separate_drops(drops, free);
    }
    if (building)
        return;
    bool shifted = false;
    for (size_t i = 0; i < drops.size(); ++i) {
        auto& body = drops[i];
        auto& pose = body.pose;
        if (before[i].first == pose.contour && before[i].second == pose.direction &&
            std::ranges::find(landed, body.id) == landed.end())
            continue;
        auto view = body.id;
        auto widget = liquid.handles.at(view);
        scene().set_bounds(widget, pose.contour.bounds());
        scene().invalidate(widget);
        shifted = true;
    }
    if (!shifted && unchanged && dt > .001f)
        ++liquid.settled_frames;
    else if (shifted)
        liquid.settled_frames = 0;
    if (!shifted)
        return;
    for (auto& body : drops) {
        auto view = body.id;
        auto& pose = body.pose;
        const bool expand = pose.submerged < .25f && !liquid.flights.contains(view);
        if (auto it = liquid.arcs.find(view); it != liquid.arcs.end() && scene().contains(it->second)) {
            scene().set_visible(it->second, expand);
            scene().set_bounds(it->second, arc_bounds(view));
            scene().invalidate(it->second);
        }
        if (auto it = liquid.arc_locks.find(view); it != liquid.arc_locks.end() && scene().contains(it->second)) {
            scene().set_visible(it->second, expand);
            scene().set_bounds(it->second, arc_lock_bounds(view));
        }
    }
    for (auto& [view, widgets] : liquid.satellites) {
        if (!desk.orbs.contains(view) || !liquid.poses.contains(view))
            continue;
        const auto& pose = liquid.poses.at(view);
        auto items = satellite_bounds(free, displayed_orb(view), widgets.size(), pose.direction, &desk, &liquid, view);
        for (size_t i = 0; i < items.size(); ++i)
            if (scene().contains(widgets[i])) {
                scene().set_visible(widgets[i], pose.submerged < .25f && !liquid.flights.contains(view));
                scene().set_bounds(widgets[i], items[i]);
            }
    }
}
void App::update_liquid(Clock::time_point now) {
    if (auto& reveal = liquid.reveal; reveal && reveal->start != Clock::time_point{}) {
        auto seconds = std::chrono::duration<float>(now - reveal->start).count();
        reveal->progress = ease(seconds / .225f);
        if (reveal->progress >= 1 || preferences_.liquid.reduce_motion)
            reveal.reset();
        scene().invalidate_surface(0);
    }
    advance_switches(now);
    advance_satellites(now);
    advance_modifier_pad(now);
    pager_tick(now);
    if (panels.layout.liquid && !home.visible && !xview.open) {
        const auto dt = std::max(0.f, std::chrono::duration<float>(now - liquid.window_tick).count());
        liquid.window_tick = now;
        std::vector<Id> landed;
        std::erase_if(liquid.flights, [&](auto& item) {
            auto it = panels.layout.orbs.find(item.first);
            if (it == panels.layout.orbs.end() || it->second.relative != item.second.end ||
                preferences_.liquid.reduce_motion)
                return true;
            auto& flight = liquid.flights.at(item.first);
            auto t = std::clamp(std::chrono::duration<float>(now - flight.launch).count() / flight.seconds, 0.f, 1.f);
            if (t >= 1) {
                landed.push_back(item.first);
                return true;
            }
            const auto q = 1 - (1 - t) * (1 - t);
            flight.current = {std::lerp(flight.start.x, flight.end.x, q), std::lerp(flight.start.y, flight.end.y, q)};
            return false;
        });
        for (auto& [view, home] : liquid.panel_homes) {
            if (view == liquid.resizing || (liquid.pages.drag && liquid.pages.drag->view == view))
                continue;
            auto shift = liquid.windows.advance(view, dt, preferences_.liquid.reduce_motion);
            auto item = liquid.panel_frames.find(view);
            if (item == liquid.panel_frames.end() || !scene().contains(item->second))
                continue;
            auto box = home;
            box.x += shift.x;
            box.y += shift.y;
            if (scene().bounds(item->second) != box)
                scene().set_bounds(item->second, box);
        }
        position_drops(now, {}, landed);
        for (auto& [view, widget] : liquid.pages.handles) {
            auto it = panels.layout.orbs.find(view);
            if (it == panels.layout.orbs.end() || !scene().contains(widget) ||
                (liquid.pages.drag && liquid.pages.drag->view == view))
                continue;
            const auto next = pager_bounds(view);
            if (scene().bounds(widget) != next)
                scene().set_bounds(widget, next);
        }
    }
    update_hands(now);
    animate_picker(now);
    if (panels.drag && scene().contains(DockGhost)) {
        if (panels.drag->waiting && now - panels.drag->proposed_since >= 220ms) {
            drag_preview(panels.drag->last);
            panels.drag->hint_pending = true;
        }
        if (panels.drag->hint_pending)
            drag_hint();
    }
    if (!liquid.ring && !scene().modal()) {
        if (panels.drag && panels.drag->kind == Grip::Tab && !panels.drag->moved && now - panels.drag->since >= hold) {
            show_ring(panels.drag->view, panels.drag->down, RingKind::Panel);
        } else if (liquid.contact && !liquid.contact->resize && !liquid.contact->moved &&
                   now - liquid.contact->since >= hold) {
            auto view = liquid.contact->view;
            const auto kind = panels.layout.panels.at(view).kind;
            show_ring(view, liquid.contact->down, kind != Panel::Tools ? RingKind::Orb : RingKind::Tool);
        }
    }
    if (liquid.tap && !liquid.ring && !liquid.contact && now - liquid.tap->second >= twice) {
        auto view = liquid.tap->first;
        liquid.tap.reset();
        if (!scene().modal())
            orb_action(view);
    }
}
namespace {
// While a droplet touches a wall its visible radius and even its center
// change with its free radius. Solve against the visible contour so the
// touched rim follows the pointer in both directions, including at corners.
void size_orb(const OrbContact& drag, OrbPlacement& orb, Box safe, Box walls) {
    auto anchor = orb_point(safe, drag.original);
    auto axis = [](float a, float low, float span, float r, float old) {
        if (a <= low + r)
            return 0.f;
        if (a >= low + span - r)
            return 1.f;
        return old;
    };
    const auto initial = radius(safe, drag.original.radius);
    orb.relative = {axis(anchor.x, safe.x, safe.w, initial, drag.original.relative.x),
                    axis(anchor.y, safe.y, safe.h, initial, drag.original.relative.y)};
    const auto inset = drag.initial_depth;
    const auto miss = [&](float r) {
        auto candidate = orb;
        candidate.radius = r;
        DropPose pose;
        pose.advance({}, safe, walls, candidate, true);
        return inset - pose.contour.depth(drag.position);
    };
    auto min = radius(safe, 0.f);
    auto max = radius(safe, std::max(safe.w, safe.h));
    if (miss(initial) > 0)
        min = initial;
    else
        max = initial;
    for (int i = 0; i < std::numeric_limits<float>::digits; ++i) {
        auto t = (min + max) * .5f;
        if (t == min || t == max)
            break;
        if (miss(t) > 0)
            min = t;
        else
            max = t;
    }
    orb.radius = (min + max) * .5f;
}
}  // namespace
void App::orb_input(Id view, Id id, const ui::Event& e) {
    using enum ui::Input;
    auto& desk = panels.layout;
    if (!desk.orbs.contains(view))
        return;
    auto& orb = desk.orbs.at(view);
    resize_input(id, view, e);
    auto& contact = liquid.contact;
    auto kind = desk.panels.at(view).kind;
    if (e.type == Cancel || e.type == Blur) {
        if (contact && contact->view == view) {
            orb = contact->original;
            orb.relative = contact->home;
            if (kind == Panel::Timing)
                show_pager_snap(0);
            contact.reset();
            liquid.ring.reset();
            liquid.tap.reset();
            rebuild = true;
        }
        return;
    }
    if (e.type == Context) {
        show_ring(view, center(scene().bounds(id)), kind != Panel::Tools ? RingKind::Orb : RingKind::Tool);
        return;
    }
    if (e.type == Down) {
        auto& c = contact.emplace();
        c.view = view;
        c.widget = id;
        c.down = c.position = e.position;
        c.home = orb.relative;
        c.original = displayed_orb(view);
        if (liquid.flights.erase(view))
            orb.relative = c.original.relative;
        c.since = Clock::now();
        c.sample_ns = contact_time(e);
        const auto& contour = liquid.poses.at(view).contour;
        c.initial_depth = contour.depth(e.position);
        c.resize = liquid.poses.at(view).size_handle(e.position);
        liquid.active = view;
        if (e.button == 3) {
            c.resize = false;
            show_ring(view, c.down, kind != Panel::Tools ? RingKind::Orb : RingKind::Tool);
            return;
        }
        if (liquid.tap && liquid.tap->first != view)
            liquid.tap.reset();
        return;
    }
    if (!contact || contact->view != view || (e.type != Move && e.type != Up))
        return;
    if (liquid.ring) {
        if (e.type == Up)
            contact.reset();
        ring_input(e, true);
        return;
    }
    auto& c = *contact;
    c.sample(e);
    if (distance(c.down, c.position) > ui::drag_threshold(e.device))
        c.moved = true;
    auto vec = P{e.position.x - c.down.x, e.position.y - c.down.y};
    if (c.moved) {
        liquid.tap.reset();
        liquid.displaced[view] = {};
        liquid.floating.forget(view);
        if (c.resize)
            orb.relative = c.original.relative;
        if (c.resize) {
            size_orb(c, orb, liquid.free, liquid.walls);
        } else {
            auto at = orb_point(liquid.free, c.original);
            orb.relative = relative(liquid.free, keep_inside({at.x + vec.x, at.y + vec.y}, liquid.free, orb.radius));
        }
        position_drops(Clock::now());
    }
    if (c.moved && liquid.panel_homes.contains(view) && !orb.pager()) {
        auto next = compact_home(view);
        liquid.panel_homes[view] = next;
        compact_pressure(view, next);
        if (auto found = liquid.panel_frames.find(view);
            found != liquid.panel_frames.end() && scene().contains(found->second))
            scene().set_bounds(found->second, next);
    }
    if (kind == Panel::Timing && c.moved && !c.resize) {
        const auto target = pager_snap(view, c.position, orb_bounds(liquid.free, orb));
        show_pager_snap(target);
    }
    if (e.type != Up)
        return;
    const auto finish = *contact;
    contact.reset();
    auto now = Clock::now();
    if (finish.moved) {
        auto at = orb_point(liquid.free, orb);
        // A short flick on a tool wheel still selects its satellite. A fast
        // outward throw continues from release along the last measured tangent.
        const auto v = finish.release_velocity;
        const float speed = std::hypot(v.x, v.y);
        const auto free = liquid.free;
        const float r = radius(free, orb.radius);
        if (!finish.resize && !liquid.pages.snap_target && !orb.open && speed > 810 &&
            distance(finish.down, finish.position) > std::max(48.f, 1.55f * r) &&
            (e.time_ns || now - finish.since > 14ms)) {
            auto intercept = [](float at, float v, float lo, float hi) {
                if (std::abs(v) < 1.f)
                    return std::numeric_limits<float>::infinity();
                return std::max(0.f, ((v > 0 ? hi : lo) - at) / v);
            };
            auto tx = intercept(at.x, v.x, free.x + r, free.x + free.w - r);
            auto ty = intercept(at.y, v.y, free.y + r, free.y + free.h - r);
            const auto t = std::min(tx, ty);
            if (t < .48f || speed > 1800.f) {
                const auto from = orb.relative;
                const auto dest = keep_inside({at.x + t * v.x, at.y + t * v.y}, free, r);
                auto target = relative(free, dest);
                if (tx <= ty)
                    target.x = v.x > 0 ? 1.f : 0.f;
                else
                    target.y = v.y > 0 ? 1.f : 0.f;
                orb.relative = target;
                if (!preferences_.liquid.reduce_motion && t > .004f) {
                    const auto len = std::clamp(t * 1.45f, .105f, .41f);
                    liquid.flights[view] = {from, target, from, now, len};
                }
                liquid.driver = view;
                liquid.floating.forget(view);
                liquid.displaced.erase(view);
                liquid.tap.reset();
                panels.changed = rebuild = true;
                return;
            }
        }
        auto snap = [&](float& coord, float low, float length) {
            auto r = radius(liquid.safe, orb.radius);
            auto gap = length - 2 * r;
            if (gap <= 0)
                return false;
            auto dx = coord - low - r;
            if (dx < r * .32f || gap - dx < r * .32f) {
                coord = low + r + (dx > gap * .5f ? gap : 0);
                return true;
            }
            return false;
        };
        bool wall = false;
        if (!finish.resize) {
            auto horizontal = snap(at.x, free.x, free.w);
            auto vertical = snap(at.y, free.y, free.h);
            wall = horizontal || vertical;
            orb.relative = relative(free, at);
            if (horizontal)
                orb.relative.x = orb.relative.x > .5f ? 1.f : 0.f;
            if (vertical)
                orb.relative.y = orb.relative.y > .5f ? 1.f : 0.f;
        }
        const bool flick = !wall && !finish.resize && now - finish.since < 220ms &&
                           distance(finish.down, finish.position) > finish.original.radius * .65f &&
                           distance(finish.down, finish.position) < finish.original.radius * 4;
        // A quick action is aimed from the displayed handle. Its deflection
        // and any panel avoidance belong only to that gesture, never to disk.
        if ((flick && orb.role != OrbRole::Modifiers) || (kind == Panel::Timing && !finish.resize)) {
            orb = finish.original;
            orb.relative = finish.home;
        } else
            liquid.driver = view;
        if (kind == Panel::Timing && !finish.resize) {
            const auto target = liquid.pages.snap_target;
            if (flick && !target) {

                auto p = orb_point(liquid.free, finish.original), mid = center(liquid.free);
                orb.edge = std::abs(vec.x) > std::abs(vec.y) ? (p.y < mid.y ? Edge::Above : Edge::Below)
                                                             : (p.x < mid.x ? Edge::Left : Edge::Right);
                orb.open = true;
                desk.panels.at(view).vertical = side(orb.edge);
            } else {

                finish_timing_drag(view, finish.position, desk.panels.at(view).vertical, target);
            }
        } else if (flick && kind == Panel::LightTable) {

            const auto areas =
                satellite_bounds(liquid.free, finish.original, 2, liquid.poses[view].direction, &desk, &liquid, view);
            for (std::size_t i = 0; i < areas.size(); ++i)
                if (hit(finish.position, areas[i])) {
                    light_quick_action(view, i);
                    return;
                }
            orb_action(view);
        } else if (flick && kind == Panel::Tools) {

            auto slots = orb_children(view);
            auto areas = satellite_bounds(liquid.free, finish.original, slots.size(), liquid.poses[view].direction,
                                          &desk, &liquid, view);
            for (std::size_t i = 0; i < areas.size(); ++i)
                if (hit(finish.position, areas[i])) {
                    choose_orb_member(view, slots[i]);
                    return;
                }
            const auto direction = (std::abs(vec.x) > std::abs(vec.y) ? -vec.x : -vec.y) >= 0 ? 1 : -1;
            auto choices = orb_choices(orb_family(view));
            if (!choices.empty()) {
                auto current = orb_member(orb_family(view)).key();
                auto selected = std::ranges::find(choices, current, &OrbTool::key);
                auto i = selected == choices.end() ? 0 : std::size_t(selected - choices.begin());
                i = direction > 0 ? (i + 1) % choices.size() : (i + choices.size() - 1) % choices.size();
                choose_orb_member(view, choices[i]);
            }
        } else if (flick && orb.role != OrbRole::Modifiers) {

            if (kind == Panel::Filmstrip || kind == Panel::Drawing || kind == Panel::Subview)
                step(vec.x >= 0 ? 1 : -1);
            else
                orb_action(view);
        }
        panels.changed = rebuild = true;
        return;
    }
    if (orb.role == OrbRole::Draft || orb.role == OrbRole::Playback || orb.role == OrbRole::ColorPick ||
        orb.role == OrbRole::Modifiers) {
        liquid.tap.reset();
        orb_action(view);
        return;
    }
    if (liquid.tap && liquid.tap->first == view && now - liquid.tap->second < twice) {
        liquid.tap.reset();
        show_ring(view, center(scene().bounds(id)), kind != Panel::Tools ? RingKind::Orb : RingKind::Tool);
    } else
        liquid.tap = std::pair{view, now};
}
void App::draw_orb(ui::Painter& p, Box r, Id view) {
    auto& u = panels.layout;
    if (!u.orbs.contains(view) || (liquid.ring && liquid.ring->view == view && liquid.ring->kind != RingKind::Color))
        return;
    auto& ball = u.orbs.at(view);
    auto kind = u.panels.at(view).kind;
    auto theme = ui::palette(scene().theme());
    auto& pose = liquid.poses.at(view);
    auto body = pose.core();
    auto rad = std::min({pose.radius, body.w * .5f, body.h * .5f});
    const auto shrink = 1.f - .6f * std::min(.39f, std::hypot(pose.squeeze.x, pose.squeeze.y));
    auto at = center(body);
    auto base = theme.panel;
    auto edge = chrome::orb.rim(scene().theme());
    if (preferences_.placement != GlassPlacement::Off) {
        auto g = droplet_glass(scene().glass(), rad);
        base = appearance.glass_tint(scene().theme());
        p.glass_shape(pose.contour, base, g);
        base.a = 0;
    }
    const bool active = ball.role == OrbRole::Modifiers   ? liquid.modifiers.held != 0
                        : ball.role == OrbRole::ColorPick ? liquid.picking
                        : ball.role == OrbRole::Draft     ? draft_row.has_value()
                        : ball.role == OrbRole::Playback  ? motion
                        : kind == Panel::Tools            ? orb_family(view).tag == tool_family(options.tool).tag
                                                          : ball.open || liquid.active == view;
    const bool target = liquid.pages.snap_target == view;
    const auto hint = kind == Panel::LightTable ? Color::rgb(0xff966e) : theme.accent;
    if (target)
        base = Color{hint.r, hint.g, hint.b, .38f};
    // Glass already supplies its own specular rim. A drop target uses a
    // tinted surface, and active icons keep their ink without an outline.
    if (preferences_.placement == GlassPlacement::Off)
        p.shape(pose.contour, base, edge, 1.f);
    else if (target)
        p.shape(pose.contour, base, {}, 0);
    rad *= shrink;
    if (pose.submerged > .61f || rad < 6.f)
        return;
    r = circle(at, rad);
    if (ball.role == OrbRole::Modifiers) {
        glyph(p, r, Glyph::Keyboard, active ? theme.accent : theme.ink, rad * 1.13f);
    } else if (ball.role == OrbRole::Draft) {
        glyph(p, r, Glyph::Pencil, active ? theme.accent : theme.ink, rad * 1.13f);
        glyph(p, {at.x + rad * .18f, at.y + rad * .14f, rad * .68f, rad * .68f}, Glyph::Add, theme.accent, rad * .64f);
    } else if (ball.role == OrbRole::ColorPick || ball.role == OrbRole::Playback) {
        const auto color = active ? theme.accent : theme.ink;
        if (ball.role == OrbRole::ColorPick)
            glyph(p, r, Glyph::Dropper, color, rad * .99f);
        else
            playback_icon(p, r, color, rad * 1.14f);
    } else if (kind == Panel::Wheel) {
        const auto c = Color::rgb(unsigned(((options.color >> 8) & 255) << 16 | ((options.color >> 24) & 255) << 8 |
                                           ((options.color >> 40) & 255)));
        p.box(r.inset(rad * .24f), c, rad, theme.edge, 1, 1);
    } else if (ball.role == OrbRole::LightPager) {
        glyph(p, r, Glyph::Light, theme.ink, rad * .94f);
    } else if (kind == Panel::Timing) {
        glyph(p, {r.x, r.y + rad * .27f, r.w, rad * .84f}, Glyph::Timeline, theme.ink, rad * .79f);
        p.text({r.x, r.y + rad, r.w, rad * .71f}, std::to_string((motion ? motion_frame : frame) + 1), theme.ink,
               rad * .43f, ui::Align::Center);
    } else {
        const auto icon = kind == Panel::Tools     ? orb_family(view).icon
                          : kind == Panel::Drawing ? Glyph::Info
                                                   : symbol(kind);
        if (kind == Panel::Tools)
            tool_mark(p, r, mark_for(keys, class_key(orb_family(view).tag)), icon, theme.ink, rad * .94f);
        else
            glyph(p, r, icon, theme.ink, rad * .94f);
        if (kind == Panel::Tools) {
            auto c = Color::rgb(unsigned(((options.color >> 8) & 255) << 16 | ((options.color >> 24) & 255) << 8 |
                                         ((options.color >> 40) & 255)));
            p.box(circle({at.x + rad * .5f, at.y + rad * .48f}, rad * .14f), c, rad, theme.ink, 1, 1);
        }
    }
    for (int i = -1; i <= 1; ++i)
        p.box(circle(offset(at, rad - 5, 2.36f + i * .145f), 1.15f), theme.secondary, 2);
}
void App::panel_sizer(Id view, Id root, Box box, Box limits, bool left, bool above) {
    // Keep the opposite corner fixed. The resize hit target stays larger
    // than the drawn grip, including on the inside edge of a docked strip.
    const auto at = [left, above](Box b) { return Box{left ? 0 : b.w - 36, above ? 0 : b.h - 36, 36, 36}; };
    const bool popup = view == popup_view;
    const auto minimum = panels.layout.minimum(view);
    const bool vertical = panels.layout.panels.at(view).kind == Panel::Timing && panels.layout.panels.at(view).vertical;
    Widget grip{PanelSizer, root, Kind::Canvas, at(box), 8};
    grip.tip = grip.accessible_name = tr("liquid.resize_panel");
    grip.hit_test = [left, above](P p, Box b) {
        return (left ? p.x - b.x : b.x + b.w - p.x) + (above ? p.y - b.y : b.y + b.h - p.y) <= 38;
    };
    grip.paint = [this, left, above](auto& p, Box b) {
        const float x = left ? b.x + 5 : b.x + b.w - 5, y = above ? b.y + 5 : b.y + b.h - 5;
        auto c = ui::palette(scene().theme());
        for (float n : {7, 12, 17})
            p.line({x + (left ? n : -n), y}, {x, y + (above ? n : -n)}, c.secondary, 1.8f);
    };
    using Grab = std::pair<P, Box>;
    grip.on_event = [this, view, limits, left, above, minimum, vertical, popup, at,
                     down = std::make_shared<std::optional<Grab>>()](auto& s, Id id, const auto& e) {
        using enum ui::Input;
        if (e.type == Down) {
            liquid.tap.reset();
            down->emplace(e.position, s.bounds(s.get(id).parent));
            liquid.resizing = view;
            if (!popup)
                liquid.active = view;
            return;
        }
        if (!*down)
            return;
        if (e.type == Cancel || e.type == Blur) {
            liquid.resizing = 0;
            down->reset();
            rebuild = true;
            return;
        }
        if (e.type != Up && e.type != Move)
            return;
        const auto [pressed, box] = **down;
        const float dx = e.position.x - pressed.x, dy = e.position.y - pressed.y;
        if (!std::isfinite(dx) || !std::isfinite(dy))
            return;
        auto next = box;
        auto maxw = std::max(box.w, left ? box.x + box.w - limits.x : limits.x + limits.w - box.x);
        auto maxh = std::max(box.h, above ? box.y + box.h - limits.y : limits.y + limits.h - box.y);
        next.w = std::clamp(box.w + (left ? -dx : dx), std::min(maxw, minimum.x), maxw);
        next.h = std::clamp(box.h + (above ? -dy : dy), std::min(maxh, minimum.y), maxh);
        if (left)
            next.x += box.w - next.w;
        if (above)
            next.y += box.h - next.h;
        // Scene reconciles capture after each bounds change. Keep the
        // handle inside both rectangles even when a drag crosses a full grip.
        const auto parent = s.get(id).parent;
        const auto current = s.bounds(parent);
        s.set_bounds(id, at({0, 0, std::min(current.w, next.w), std::min(current.h, next.h)}));
        s.set_bounds(parent, next);
        s.set_bounds(id, at(next));
        if (panels.layout.liquid)
            compact_pressure(view, next);
        if (e.type != Up)
            return;
        liquid.resizing = 0;
        down->reset();
        if (popup)
            popup_rect = next;
        else if (auto it = panels.layout.orbs.find(view); it != panels.layout.orbs.end()) {
            it->second.panel_size = vertical ? P{next.h, next.w} : P{next.w, next.h};
            panels.changed = true;
        }
        rebuild = true;
    };
    put(std::move(grip));
}
void App::place_compact_view(Id view, Box b, int z) {
    if (b.w < 60 || b.h < 40)
        return;
    auto& v = panels.layout.panels.at(view);
    auto type = v.kind;
    panels.building = view;
    Id frame = type == Panel::Timing ? Timeline : type == Panel::Filmstrip ? Film : dynamic_id++;
    Widget back{frame, 0, Kind::Panel, b, z};
    back.radius = type == Panel::Timing ? 10 : 18;
    back.translucent = preferences_.placement != GlassPlacement::Off;
    put(back);
    liquid.panel_frames[view] = panels.control(view, frame).value();
    auto body = property_panel(type)                                ? PropertyBody
                : type == Panel::Drawing || type == Panel::Exposure ? InspectorBody
                : type == Panel::Tools                              ? ToolsBody
                                                                    : PanelScroll;
    const float pad = type == Panel::Timing ? 4 : 9;
    const auto& orb = panels.layout.orbs.at(view);
    bool left = orb.relative.x > .5f, above = orb.relative.y > .5f;
    if (type == Panel::Timing) {
        if (v.vertical)
            left = orb.edge == Edge::Right;
        else
            above = orb.edge == Edge::Below;
    }
    // A docked timeline can put its triangular resize grip next to Play
    // or More. Keep the entire control center outside that hit region.
    const float reserve = type == Panel::Timing ? 13.f : 0.f;
    const float inner = b.w - 2 * pad - reserve;
    put({body, frame, Kind::Group, {pad + (left ? reserve : 0.f), pad, inner, b.h - 2 * pad}});
    panel_contents(type, {0, 0, inner, b.h - 2 * pad});
    panel_sizer(view, frame, b, liquid.free, left, above);
    panels.building = 0;
}
Box App::compact_home(Id id) const {
    const auto& desk = panels.layout;
    const auto& o = desk.orbs.at(id);
    if (o.pager())
        return pager_home(id);
    const auto kind = desk.panels.at(id).kind;
    const auto free = liquid.free;
    const auto r = orb_bounds(free, o);
    const auto minimum = desk.minimum(id);
    const auto desired = o.panel_size.x > 0          ? o.panel_size
                         : kind == Panel::Filmstrip  ? (desk.panels.at(id).vertical ? P{138, 512} : P{512, 138})
                         : kind == Panel::Navigator  ? P{296, 206}
                         : kind == Panel::LightTable ? P{330, 468}
                         : kind == Panel::PressureIR ? P{410, 594}
                         : kind == Panel::ToolDetail ? P{532, 632}
                                                     : P{296, 326};
    const auto width = std::min(free.w, std::max(minimum.x, desired.x));
    const auto height = std::min(free.h, std::max(minimum.y, desired.y));
    const auto gap = kind == Panel::LightTable ? o.radius + 68 : 12.f;
    const auto x = o.relative.x > .5f ? r.x - gap - width : r.x + r.w + gap;
    const auto y = o.relative.y > .5f ? r.y + r.h - height : r.y;
    return {std::clamp(x, free.x, std::max(free.x, free.x + free.w - width)),
            std::clamp(y, free.y, std::max(free.y, free.y + free.h - height)), width, height};
}

void App::compact_pressure(Id held, Box box) {
    const auto& desk = panels.layout;
    auto free = liquid.free;
    if (free.empty())
        return;
    std::vector<ui::EdgePanel> windows;
    // A directly manipulated rectangle stays under the pointer. Compute every
    // other target from undisturbed anchors, independent of animation time.
    if (held && !box.empty()) {
        liquid.windows.forget(held);
        windows.push_back({held, box});
    }
    for (auto& strip : liquid.strips)
        if (strip.id != held)
            windows.push_back(strip);
    if (liquid.active != held && liquid.panel_homes.contains(liquid.active))
        windows.push_back({liquid.active, liquid.panel_homes.at(liquid.active)});
    for (auto it = liquid.panel_homes.rbegin(); it != liquid.panel_homes.rend(); ++it)
        if (it->first != held && it->first != liquid.active)
            windows.push_back({it->first, it->second});
    const bool instant = preferences_.liquid.reduce_motion || liquid.window_tick == Clock::time_point{};
    auto pressure = liquid.windows.arrange(free, windows, 9, instant);
    for (const auto& [id, home] : desk.orbs) {
        if (home.pager() || id == held)
            continue;
        auto kind = desk.panels.at(id).kind;
        auto footprint = orb_bounds(free, home);
        // Folded controls occupy the rim outside the movable workspace.
        // Release the old full-size avoidance spring, including satellites.
        // Use the saved anchor: a panel may already have pushed it inland.
        if (liquid.fold_edges && wall_normal(free, center(footprint), footprint.w / 2) != P{} &&
            !liquid.flights.contains(id)) {
            liquid.displaced[id] = liquid.floating.avoid(id, footprint, free, {}, 0, 0, instant);
            continue;
        }
        const auto children = home.role == OrbRole::Modifiers ? 4u
                              : kind == Panel::Tools          ? orb_children(id).size()
                              : kind == Panel::LightTable     ? 2u
                                                              : 0u;
        if (children)
            for (auto child : satellite_bounds(free, home, children, {}, &desk, &liquid))
                footprint = footprint.united(child);
        auto attached = std::ranges::find_if(
            desk.orbs, [id](auto& d) { return d.second.pager() && d.second.open && d.second.attached == id; });
        // A pager dragged slowly across the screen must not push its
        // attachment target out from under the approaching finger.
        const auto& drag = liquid.pages.drag;
        const bool landing =
            drag && drag->axis == PageDrag::Move && (kind == Panel::LightTable || kind == Panel::Timing);
        const auto ignore = landing ? drag->view : attached == desk.orbs.end() ? 0 : attached->first;
        auto shift =
            liquid.floating.avoid(id, footprint, free, pressure, 9, ignore, instant || !liquid.poses.contains(id));
        // During resize reduced-motion controls still need one bounds update.
        if (!held || !liquid.handles.contains(id))
            liquid.displaced[id] = shift;
    }
}

void App::compact_exit() {
    const auto safe = liquid.safe;
    Box box{safe.x + safe.w - 43, safe.y + 2, 42, 42};
    auto occupied = [&] {
        for (auto& [_, handle] : liquid.handles)
            if (scene().contains(handle) && !scene().bounds(handle).clipped(box).empty())
                return true;
        return false;
    };
    while (box.x > safe.x + 48 && occupied())
        box.x -= 48;
    Widget exit{CompactHomeOrb, 0, Kind::Button, box, 18};
    exit.plain = true;
    exit.radius = 21;
    exit.tip = exit.accessible_name = tr("liquid.toFull");
    exit.hit_test = [](P p, Box b) { return hit(p, b); };
    exit.paint = [this](auto& p, Box b) {
        auto c = ui::palette(scene().theme());
        auto drop = ui::droplet(center(b), b.w / 2, liquid.walls, {0, -1}, .86f);
        if (preferences_.placement == GlassPlacement::Off)
            p.shape(drop, c.panel, c.edge, 1);
        else
            p.glass_shape(drop, appearance.glass_tint(scene().theme()), droplet_glass(scene().glass(), 21));
        glyph(p, b, Glyph::Layout, c.ink, 19);
    };
    exit.on_event = [this](auto&, Id, const auto& e) {
        if (e.type == ui::Input::Action)
            set_compact(false);
    };
    put(std::move(exit));
}
void App::liquid_workspace(Box screen) {
    auto& desk = panels.layout;
    panels.cells.clear();
    panels.host = liquid.safe;
    if (!liquid.modifiers.contacts.empty() || !liquid.modifiers.flights.empty()) {
        std::erase_if(liquid.modifiers.contacts, [&](const auto& entry) {
            auto it = desk.orbs.find(entry.second.view);
            return it == desk.orbs.end() || it->second.role != OrbRole::Modifiers;
        });
        refresh_modifier_pad(file_view.open || xview.open || bool(liquid.ring));
    }
    if (file_view.open && !motion) {
        liquid.free = liquid.safe;
        auto area = liquid.safe;
        if (liquid.menu) {
            area.y += 65;
            area.h -= 65;
        }
        file_workspace(area);
        if (liquid.menu && !file_view.modal() && !cut.visible() && !modal_settings && !movie_dialog.visible)
            top_menu();
        return;
    }
    if (xview.open && project.has_sheet_view() && !motion) {
        liquid.free = liquid.safe;
        auto area = liquid.safe;
        if (liquid.menu) {
            area.y += 65;
            area.h -= 65;
        }
        sheet_workspace(area);
        status_toast(area, true);
        if (liquid.menu && !alignment && !cut.visible() && !xview.dialog && !modal_settings && !liquid.settings &&
            !popup_view && !movie_dialog.visible && !motion_options && !modal_color && !modal_plugins &&
            !modal_references && !shortcuts_open && !panels.manager)
            top_menu();
        return;
    }
    document_panel(screen);
    Box free = liquid.safe;
    std::vector<Id> order;
    for (auto& [id, orb] : desk.orbs)
        if (id != liquid.active && id != desk.standard_pager)
            order.push_back(id);
    if (desk.orbs.contains(liquid.active) && liquid.active != desk.standard_pager)
        order.push_back(liquid.active);
    int z = 2;
    std::erase_if(liquid.poses, [&](const auto& item) { return !desk.orbs.contains(item.first); });
    liquid.free = free;
    const auto now = Clock::now();
    const bool show_arcs = has_pen_arcs();
    auto& strips = liquid.strips;
    // Sample the animated pose before reserving space. The same decision
    // governs the strip, its controls and the floating layout obstacles.
    for (auto id : order) {
        const auto& home = desk.orbs.at(id);
        if (home.pager())
            continue;
        auto& pose = liquid.poses[id];
        // With motion disabled pressure releases the displacement in this
        // same layout. Sample the saved edge position before placing panels.
        const bool instant_edge = preferences_.liquid.reduce_motion && liquid.fold_edges &&
                                  wall_normal(free, orb_point(free, home), radius(free, home.radius)) != P{};
        auto o = instant_edge ? home : displayed_orb(id);
        pose.advance(now, free, liquid.walls, o, preferences_.liquid.reduce_motion, edge_fold(*this, id, pose, o, now));
    }
    auto tucked = [&](Id id) {
        const auto& orb = desk.orbs.at(id);
        const auto owner = orb.pager() ? orb.attached : id;
        auto pose = liquid.poses.find(owner);
        return pose != liquid.poses.end() && pose->second.panel_tucked;
    };
    std::erase_if(liquid.displaced, [&](const auto& pair) {
        if (desk.orbs.contains(pair.first))
            return false;
        liquid.floating.forget(pair.first);
        return true;
    });
    if (project.production() && project.sheet() && !motion && !liquid.ring) {
        auto& badge = liquid.completion;
        if (badge.serial != project_serial || badge.drawing != project.active_id() ||
            badge.frame != frame || badge.track != track) {
            badge = {project_serial, project.active_id(), frame, track, now + 1450ms, true, false};
        }
        const float width = std::min(badge.expanded ? 324.f : 37.f, std::max(1.f, free.w - 16));
        Box tag{free.x + (free.w - width) * .5f, free.y + (liquid.menu ? 69.f : 0.f), width, 37};
        canvas_completion(0, tag);
    } else
        liquid.completion = {};
    if (!motion || motion_timeline)
        for (auto id : order) {
            auto& o = desk.orbs.at(id);
            auto& panel = desk.panels.at(id);
            if (panel.kind != Panel::Timing || !o.open || o.pager() || tucked(id))
                continue;
            auto slot = dock_strip(free, o, strips);
            if (slot.empty())
                continue;
            panel.vertical = side(o.edge);
            if (o.panel_size.x > 0) {
                auto& length = panel.vertical ? slot.h : slot.w;
                auto& start = panel.vertical ? slot.y : slot.x;
                const auto wanted = std::min(length, o.panel_size.x);
                if ((panel.vertical ? o.relative.y : o.relative.x) > .5f)
                    start += length - wanted;
                length = wanted;
            }
            place_compact_view(id, slot, z++);
            strips.push_back({id, slot, o.edge});
        }
    for (auto id : order) {
        const auto& o = desk.orbs.at(id);
        if (!o.open || tucked(id) || (o.attached && desk.orbs.contains(o.attached) && desk.orbs.at(o.attached).open))
            continue;
        const auto kind = desk.panels.at(id).kind;
        if ((o.pager() && !motion) || (kind != Panel::Timing && kind != Panel::Tools && kind != Panel::Commands))
            liquid.panel_homes[id] = compact_home(id);
    }
    compact_pressure();
    position_drops(now, order);
    if (liquid.window_tick == Clock::time_point{})
        liquid.window_tick = now;
    for (auto id : order) {
        const auto kind = desk.panels.at(id).kind;
        auto o = displayed_orb(id);
        if (o.pager()) {
            if (liquid.panel_homes.contains(id)) {
                pager_control(id, z);
                if (o.attached)
                    liquid.panel_frames[o.attached] = liquid.pages.handles.at(id);
            }
            continue;
        }
        auto& pose = liquid.poses.at(id);
        const auto r = pose.contour.bounds();
        if (liquid.panel_homes.contains(id)) {
            auto b = liquid.panel_homes.at(id);
            const auto offset = liquid.windows.displacement(id);
            b.x += offset.x;
            b.y += offset.y;
            place_compact_view(id, b, z++);
        }
        const Id control = kind == Panel::LightTable && !scene().contains(14508)      ? 14508
                           : o.role == OrbRole::Modifiers && !scene().contains(14520) ? 14520
                                                                                      : dynamic_id++;
        Widget w{control, 0, Kind::Canvas, r, z++};
        if (kind == Panel::LightTable)
            w.accessible_name = panel_type(kind).title();
        w.hit_test = [this, id](P at, Box) {
            auto it = liquid.poses.find(id);
            return it != liquid.poses.end() && it->second.contour.contains(at);
        };
        w.tip = kind == Panel::Timing ? tr("liquid.timing") : panel_type(kind).title() + "  ·  " + tr("liquid.size");
        if (kind == Panel::Tools)
            w.tip = orb_family(id).label() + " · " + tr("liquid.size");
        if (o.role == OrbRole::LightPager)
            w.tip = w.accessible_name = tr("pager.light");
        if (o.role == OrbRole::Playback || o.role == OrbRole::ColorPick)
            w.tip = w.accessible_name =
                tr(o.role == OrbRole::Playback ? (playing ? "top.pause" : "pager.play") : "pager.pick");
        if (o.role == OrbRole::Modifiers) {
            w.accessible_name = tr("orb.modifiers");
            w.tip = tr("orb.modifierHint");
            w.selected = liquid.modifiers.held != 0;
        }
        if (o.role == OrbRole::Draft) {
            w.tip = w.accessible_name = tr("draft.quick");
            w.selected = draft_row.has_value();
        }
        if (o.role == OrbRole::ColorPick)
            w.selected = liquid.picking;
        if (o.role == OrbRole::Playback) {
            w.selected = bool(motion);
            paper_loop.controls.push_back(w.id);
        }
        w.paint = [this, id](auto& p, auto r) { draw_orb(p, r, id); };
        w.on_event = [this, id](auto&, auto widget, const auto& e) { orb_input(id, widget, e); };
        liquid.handles[id] = w.id;
        put(std::move(w));
        if (o.role == OrbRole::Modifiers) {
            modifier_satellites(id, z);
        } else if (kind == Panel::Tools) {
            orbit_satellites(id, z);
            if (show_arcs && orb_family(id).tag == tool_family(options.tool).tag)
                pen_arcs(id, z);
        } else if (kind == Panel::LightTable) {
            light_drop_targets[liquid.handles.at(id)] = {id, ReferenceScope::Drawing};
            light_satellites(id, z);
        }
        if (pose.submerged >= .25f || liquid.flights.contains(id)) {
            if (auto i = liquid.arcs.find(id); i != liquid.arcs.end())
                scene().set_visible(i->second, false);
            if (auto i = liquid.arc_locks.find(id); i != liquid.arc_locks.end())
                scene().set_visible(i->second, false);
            if (auto i = liquid.satellites.find(id); i != liquid.satellites.end())
                for (auto child : i->second)
                    scene().set_visible(child, false);
        }
    }
    if (!liquid.modifiers.controls.empty())
        modifier_overlay(z);
    if (liquid.menu && !alignment && !modal_references && !modal_assignment && !modal_previews && !cut.visible() &&
        !xview.dialog && !liquid.ring && !liquid.settings && !modal_settings && !modal_mapping && !modal_color &&
        !movie_dialog.visible && !motion_options && !popup_view && !panels.manager && !shortcuts_open &&
        !modal_report && !modal_plugins)
        top_menu();
    status_toast(free, false);
}
void App::light_quick_action(Id view, std::size_t which) {
    liquid.tap.reset();
    if (!project.active_id() || (!which && project.blank()) || motion || gesture)
        return;
    const bool needs_reference = which && !can_move_reference();
    if (auto it = panels.layout.orbs.find(view); it != panels.layout.orbs.end())
        it->second.open = needs_reference;
    liquid.active = view;
    panels.changed = rebuild = true;
    if (needs_reference) {
        message(tr("light.add_ref_first"));
        return;
    }
    if (which)
        select_tool(Tool::LightMove);
    else
        start_alignment();
}
void App::modifier_satellites(Id view, int& z) {
    const auto areas = satellite_bounds(liquid.free, displayed_orb(view), 4, liquid.poses.at(view).direction,
                                        &panels.layout, &liquid, view);
    static constexpr unsigned bits[]{ModifierPad::primary, ui::Alt, ui::Shift, ModifierPad::space};
#ifdef __APPLE__
    constexpr const char* labels[]{"input.command", "input.option", "input.shift", "input.space_2"};
#else
    constexpr const char* labels[]{"input.ctrl", "input.alt", "input.shift", "input.space_2"};
#endif
    auto& pad = liquid.modifiers;
    for (unsigned i = 0; i < areas.size(); ++i) {
        const auto bit = bits[i];
        const Id action = 14521 + i;
        Widget key{scene().contains(action) ? dynamic_id++ : action, 0, Kind::Canvas, areas[i], z++};
        liquid.satellites[view].push_back(key.id);
        pad.controls.emplace(key.id, ModifierPad::Key{view, bit});
        key.hit_test = hit;
        key.radius = areas[i].w / 2;
        key.enabled = bit != ModifierPad::space || (keys.flags & 16);
        key.selected = (pad.held & bit) != 0;
        key.accessible_name = tr(labels[i]);
        key.tip = key.enabled ? tr("orb.holdModifier") + " " + key.accessible_name : tr("orb.enableSpace");
        key.paint = [this, view, bit, name = key.accessible_name, enabled = key.enabled](auto& p, Box box) {
            if (liquid.ring && liquid.ring->view == view)
                return;
            const auto colors = ui::palette(scene().theme());
            const bool on = liquid.modifiers.held & bit;
            const auto& pad = liquid.modifiers;
            const bool away = std::ranges::any_of(pad.contacts,
                                                  [&](auto& item) {
                                                      const auto& press = item.second;
                                                      return press.view == view && press.dragging && (press.mask & bit);
                                                  }) ||
                              std::ranges::any_of(pad.flights, [&](const auto& flight) {
                                  return flight.view == view && flight.bit == bit;
                              });
            if (!on)
                box = box.inset(1.6f);
            if (away) {
                auto rim = colors.accent;
                rim.a = .7f;
                p.box(box.inset(3), ui::Color::rgb(0x182238, .42f), box.w / 2, rim, 1.2f);
            } else {
                glass(*this, p, box, box.w / 2);
                if (on)
                    p.box(box.inset(1), colors.accent, box.w / 2);
            }
            auto ink = away ? colors.accent : on ? colors.on_accent : colors.ink;
            if (!enabled)
                ink.a = .45f;
            const float size = box.w * (name.size() <= 3 ? .44f : name.size() <= 6 ? .29f : .22f);
            p.text(box, name, ink, size, ui::Align::Center);
        };
        put(std::move(key));
    }
}
void App::light_satellites(Id view, int& z) {
    auto& desk = panels.layout;
    const auto areas =
        satellite_bounds(liquid.free, displayed_orb(view), 2, liquid.poses.at(view).direction, &desk, &liquid, view);
    for (std::size_t i = 0; i < areas.size(); ++i) {
        const Id action = 14506 + i;
        Widget w{scene().contains(action) ? dynamic_id++ : action, 0, Kind::Button, areas[i], z++};
        liquid.satellites[view].push_back(w.id);
        w.hit_test = hit;
        w.enabled = project.active_id() && (!project.blank() || (i && can_move_reference())) && !motion;
        w.radius = areas[i].w / 2;
        w.plain = true;
        w.accessible_name = w.tip = tr(i ? "light.pose_action" : "light.align_action");
        w.paint = [this, view, i, enabled = w.enabled](auto& p, Box box) {
            if (liquid.ring && liquid.ring->view == view)
                return;
            auto c = ui::palette(scene().theme());
            const bool on = i ? free_transform && free_transform->lighting() : bool(alignment);
            glass(*this, p, box, box.w / 2);
            if (on)
                p.box(box.inset(2), c.accent, box.w / 2);
            auto ink = on ? c.on_accent : c.ink;
            if (!enabled)
                ink.a = .45f;
            glyph(p, box, i ? Glyph::LightMove : Glyph::Onion, ink, box.w * .56f);
        };
        w.on_event = [this, view, i](auto&, Id, const auto& e) {
            if (e.type == ui::Input::Action)
                light_quick_action(view, i);
        };
        put(std::move(w));
    }
}
void App::advance_satellites(Clock::time_point now) {
    std::erase_if(liquid.wheels, [this, now](auto& pair) {
        auto& m = pair.second;
        if (!m.overlay || !scene().contains(m.overlay))
            return true;
        if (m.capture && m.edge && now >= m.advance) {
            const auto shown = liquid.satellites.at(pair.first).size();
            const auto limit = float(m.count - std::min(m.count, shown));
            m.from = m.shift;
            m.target = std::clamp(m.target + m.edge, 0.f, limit);
            if (!m.target || m.target >= limit)
                m.edge = 0;
            m.advance = now + 175ms;
            m.released = now;
        }
        if (m.lens.advance(now, preferences_.liquid.reduce_motion))
            scene().invalidate(m.overlay);
        if (m.released == Clock::time_point{})
            return false;
        const auto t = std::clamp(std::chrono::duration<float>(now - m.released).count() / (m.capture ? .12f : .185f), 0.f, 1.f);
        const auto u = 1 - t;
        m.shift = std::lerp(m.from, m.target, 1 - u * u * u);
        if (t >= 1 || preferences_.liquid.reduce_motion) {
            m.shift = m.target;
            m.released = {};
        }
        scene().invalidate(m.overlay);
        return false;
    });
}
void App::orbit_satellites(Id view, int& z) {
    auto& desk = panels.layout;
    auto orb = displayed_orb(view);
    auto visible = orb_children(view);
    if (visible.empty())
        return;
    const auto& family = orb_family(view);
    auto areas =
        satellite_bounds(liquid.free, orb, visible.size(), liquid.poses.at(view).direction, &desk, &liquid, view);
    auto choices = std::make_shared<std::vector<OrbTool>>(orb_choices(family));
    const auto n = choices->size();
    auto& turn = liquid.wheels[view];
    const float first = float(visible.front().ordinal - 1);
    if (turn.group != family.tag || turn.count != n || preferences_.liquid.reduce_motion) {
        turn = {};
        turn.count = n;
        turn.group = family.tag;
        turn.shift = turn.target = first;
    } else if (!turn.capture && turn.target != first) {
        turn.from = first + std::remainder(turn.shift - first, float(n));
        turn.shift = turn.from;
        turn.target = first;
        turn.released = Clock::now();
    }
    const auto draw = [this](ui::Painter& p, Box b, const OrbTool& member, float alpha) {
        const auto c = ui::palette(scene().theme());
        const bool on =
            options.tool == member.tool && (member.slot.empty() || keys.current(member.tool) == member.slot);
        if (alpha > .98f)
            glass(*this, p, b, b.w / 2);
        else {
            auto fill = c.panel, edge = c.edge;
            fill.a *= alpha;
            edge.a *= alpha;
            p.box(b, fill, b.w / 2, edge, 1);
        }
        if (on) {
            auto fill = c.accent;
            fill.a *= alpha;
            p.box(b.inset(2), fill, b.w / 2);
        }
        auto ink = on ? c.on_accent : c.ink;
        ink.a *= alpha;
        if (member.slot.empty())
            tool_mark(p, b, mark_for(keys, member.key()), symbol(member.tool), ink, b.w * .49f);
        else {
            auto icon = b;
            icon.h *= .55f;
            icon.y += b.w * .07f;
            tool_mark(p, icon, mark_for(keys, member.key()), symbol(member.tool), ink, b.w * .38f);
            p.text({b.x, b.y + b.h * .54f, b.w, b.h * .42f}, std::to_string(member.ordinal), ink,
                   std::min(12.f, b.w * .28f), ui::Align::Center);
        }
    };
    for (std::size_t i = 0; i < visible.size(); ++i) {
        const auto member = visible[i];
        Widget button{dynamic_id++, 0, Kind::Canvas, areas[i], z++};
        liquid.satellites[view].push_back(button.id);
        button.hit_test = hit;
        button.accessible_name = button.tip = member.title;
        button.paint = [this, member, view, draw](auto& p, Box b) {
            if (liquid.ring && liquid.ring->view == view)
                return;
            auto it = liquid.wheels.find(view);
            if (it != liquid.wheels.end() && it->second.moving())
                return;
            draw(p, b, member, 1.f);
        };
        button.on_event = [this, view, choices, i](auto& s, Id id, const auto& e) {
            using enum ui::Input;
            auto it = liquid.wheels.find(view);
            if (it == liquid.wheels.end() || choices->empty())
                return;
            auto& m = it->second;
            if (e.type == Down) {
                liquid.tap.reset();
                m.capture = id;
                m.released = {};
                m.shift = m.target;
                m.slot = i;
                m.edge = 0;
                s.claim_drag();
            }
            if (m.capture != id)
                return;
            if (e.type != Down && e.type != Move && e.type != Up && e.type != Cancel && e.type != Blur)
                return;
            const auto& satellites = liquid.satellites.at(view);
            if (e.type == Move || e.type == Up) {
                float best = s.bounds(id).w * 1.15f;
                m.slot.reset();
                for (std::size_t j = 0; j < satellites.size(); ++j) {
                    if (!s.contains(satellites[j]))
                        continue;
                    float d = distance(e.position, center(s.bounds(satellites[j])));
                    if (d < best) {
                        m.slot = j;
                        best = d;
                    }
                }
            }
            m.lens.track(e.position, m.slot && (e.type == Down || e.type == Move), Clock::now(),
                         preferences_.liquid.reduce_motion);
            int direction = 0;
            if (m.slot && satellites.size() < m.count) {
                if (!*m.slot && m.target > 0)
                    direction = -1;
                if (*m.slot + 1 == satellites.size() && std::size_t(m.target) + satellites.size() < m.count)
                    direction = 1;
            }
            if (direction != m.edge) {
                m.edge = direction;
                m.advance = Clock::now() + 325ms;
            }
            if (s.contains(m.overlay))
                s.invalidate(m.overlay);
            if (e.type != Up && e.type != Cancel && e.type != Blur)
                return;
            auto slot = std::exchange(m.slot, {});
            m.capture = 0;
            m.edge = 0;
            if (e.type == Up && slot && std::size_t(m.target) + *slot < choices->size())
                choose_orb_member(view, choices->at(std::size_t(m.target) + *slot));
            else
                rebuild = true;
        };
        put(std::move(button));
    }
    auto region = areas.front();
    for (auto b : areas)
        region = region.united(b);
    turn.overlay = dynamic_id++;
    Widget animation{turn.overlay, 0, Kind::Group, region.inset(-areas.front().w - 5), z++};
    animation.hit_test = [](P, Box) { return false; };
    animation.paint = [this, view, choices, draw](auto& p, Box) {
        auto it = liquid.wheels.find(view);
        if (it == liquid.wheels.end() || !it->second.moving() || (liquid.ring && liquid.ring->view == view))
            return;
        const auto& controls = liquid.satellites.at(view);
        const long count = long(controls.size()), n = long(choices->size());
        if (!count || !n)
            return;
        const float shift = it->second.shift;
        const auto origin = orb_point(liquid.free, displayed_orb(view));
        // Interpolate along the actual displayed arc, including near corners.
        // The entering and leaving choices share a pitch and taper at its ends.
        for (long j = long(std::floor(shift)); j <= long(std::floor(shift)) + count; ++j) {
            const float index = float(j) - shift;
            const float fade = std::clamp(std::min(index + 1, float(count) - index), 0.f, 1.f);
            if (fade < .02f)
                continue;
            const long k = std::clamp(long(std::floor(index)), 0L, std::max(0L, count - 2));
            auto r = scene().bounds(controls[k]);
            auto left = center(r), right = center(scene().bounds(controls[std::min(k + 1, count - 1)]));
            auto angle = [origin](P a) { return std::atan2(a.y - origin.y, a.x - origin.x); };
            const auto phase = angle(left) + std::remainder(angle(right) - angle(left), tau) * (index - k);
            const float radius = std::lerp(distance(left, origin), distance(right, origin), index - k);
            const auto base = offset(origin, radius, phase);
            const auto lift = it->second.lens.gain * picker_lift(distance(it->second.lens.point, base) / (r.w + 4.f));
            const auto extent = r.w * .5f * (.65f + .35f * fade + chrome::orb.satellite_lift * lift);
            auto box =
                circle(keep_inside(offset(origin, radius + r.w * .22f * lift, phase), liquid.safe, extent), extent);
            draw(p, box, choices->at(std::size_t((j % n + n) % n)), fade);
        }
    };
    put(std::move(animation));
}
void App::status_toast(Box free, bool sheet) {
    if (liquid.toast_until && !status.empty() && !liquid.ring) {
        auto width = std::min({std::max(148.f, ui::design::label_width(status) + 38), 624.f, free.w});
        const float y = sheet ? free.y + free.h - 76 : scene().contains(CanvasCompletion)
                            ? scene().bounds(CanvasCompletion).y + scene().bounds(CanvasCompletion).h + 5
                            : free.y + (liquid.menu ? 73.f : 7.f);
        Widget toast{LiquidToast, 0, Kind::Group, {free.x + (free.w - width) / 2, y, width, 33}, 16, status};
        toast.align = ui::Align::Center;
        toast.hit_test = [](auto, auto) { return false; };
        toast.paint = [this](auto& p, Box b) {
            p.capsule(b, ui::palette(scene().theme()).panel);
            const auto box = b.inset(ui::design::space.tight);
            p.text(box, ui::design::ellipsize(status, box.w), ui::caption_ink(scene().theme()), ui::design::type.body,
                   ui::Align::Center);
        };
        put(std::move(toast));
    }
}
}  // namespace retas::studio
