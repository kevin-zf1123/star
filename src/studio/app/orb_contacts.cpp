#include "app.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>

namespace retas::studio {
namespace {
using P = ui::Point;
using Box = ui::Rect;
float dot(P a, P b) {
    return a.x * b.x + a.y * b.y;
}
float norm(P a) {
    return std::hypot(a.x, a.y);
}
P delta(P a, P b) {
    return {a.x - b.x, a.y - b.y};
}
P scaled(P a, float x) {
    return {a.x * x, a.y * x};
}
P plus(P a, P b) {
    return {a.x + b.x, a.y + b.y};
}

// Maximum projection of a disk clipped by a plane. The plane and the
// projection vector may already have been transformed into ellipse space.
float clipped(P n, float r, P plane, float limit) {
    const auto length = norm(plane);
    const auto tangent = norm(n);
    if (length < 1e-6f || dot(n, plane) * r <= limit * tangent)
        return r * tangent;
    const float along = limit / length;
    if (along < -r)
        return -std::numeric_limits<float>::infinity();
    const float side = std::sqrt(std::max(0.f, r * r - along * along));
    return (dot(n, plane) * along + std::abs(n.x * plane.y - n.y * plane.x) * side) / length;
}

// Bound the visible half of the same lens used by Contour::depth. The
// compressed axis shortens as its perpendicular stretches. The flattened
// front face is a further intersection, so a squeezed orb can pass through
// a gap that would be too small for its original circle.
float support(const ui::Contour& shape, P n) {
    const auto& cap = shape.circles.front();
    const auto center = dot(cap.center, n);
    if (!shape.contact)
        return center + cap.radius;
    const auto [spread, push] = *shape.contact;
    const auto force = norm(push);
    const auto scale = 1 - .66f * force;
    const P axis = force > .0001f ? scaled(push, 1 / force) : P{};
    auto transform = [&](P v) {
        if (axis == P{})
            return v;
        return plus(scaled(v, 1 / scale), scaled(axis, (scale - 1 / scale) * dot(axis, v)));
    };
    const auto direction = transform(n);
    auto face = [&](float extra) {
        return clipped(direction, cap.radius + extra, transform(axis), cap.radius * (1 - force) + extra);
    };
    auto extent = face(0);
    // At wall distance g the smooth union can add at most
    // (sqrt(spread)-sqrt(g))^2 to the cap radius. Enclose each thin strip
    // by its outer ellipse and both clipping planes. A submerged cap
    // contributes just its exposed shoulders, even with its centre outside.
    auto wall = [&](P inward, float gap, float reach) {
        if (reach <= 0 || gap > cap.radius * 1.4f + reach * 2)
            return;
        const auto plane = transform(inward);
        constexpr unsigned slices = 6;
        for (unsigned i = 0; i < slices; ++i) {
            const auto a = float(i) / slices, b = float(i + 1) / slices;
            const auto extra = reach * (1 - a) * (1 - a), r = cap.radius + extra;
            auto band = std::min({face(extra), clipped(direction, r, plane, reach * b * b - gap),
                                  clipped(direction, r, scaled(plane, -1), gap - reach * a * a)});
            extent = std::max(extent, band);
        }
    };
    auto w = shape.walls;
    if (spread.x > 0) {
        wall({1, 0}, cap.center.x - w.x, spread.x);
        wall({-1, 0}, w.x + w.w - cap.center.x, spread.x);
    }
    if (spread.y > 0) {
        wall({0, 1}, cap.center.y - w.y, spread.y);
        wall({0, -1}, w.y + w.h - cap.center.y, spread.y);
    }
    const auto box = shape.bounds();
    return std::min(center + extent, dot(n, {box.x + (n.x > 0 ? box.w : 0), box.y + (n.y > 0 ? box.h : 0)}));
}

struct Travel {
    P limit{};
    float available{};
    Travel(const DropBody& body, Box safe, P direction) {
        auto at = body.pose.anchor;
        const auto r = body.pose.radius;
        auto range = [&](float x, float lo, float span, float component) {
            auto edge = component > 0 ? lo + span - r : lo + r;
            return std::max(0.f, (edge - x) * (component > 0 ? 1 : -1));
        };
        limit = {range(at.x, safe.x, safe.w, direction.x), range(at.y, safe.y, safe.h, direction.y)};
        if (body.constrained) {
            const auto edge = snap_edge(safe, body.home);
            if (edge == ui::DockEdge::Left || edge == ui::DockEdge::Right)
                limit.x = 0;
            else
                limit.y = 0;
        }
        available = std::abs(direction.x) * limit.x + std::abs(direction.y) * limit.y;
    }
    P movement(P direction, float distance) const {
        const auto x = std::abs(direction.x), y = std::abs(direction.y);
        float dx = distance * x, dy = distance * y;
        if (dx > limit.x && y > 1e-5f)
            dy = (distance - x * limit.x) / y;
        if (dy > limit.y && x > 1e-5f)
            dx = (distance - y * limit.y) / x;
        return {std::copysign(std::clamp(dx, 0.f, limit.x), direction.x),
                std::copysign(std::clamp(dy, 0.f, limit.y), direction.y)};
    }
};
void move(DropBody& body, P by, Box safe) {
    const auto length = dot(by, by);
    if (length < 1e-8f)
        return;
    auto& pose = body.pose;
    auto next = plus(pose.anchor, by);
    pose.deflection = delta(next, body.home);
    // Remove inward speed at contact. Tangential movement and the free
    // return spring are retained, including through a change of direction.
    const auto v = std::min(0.f, dot(pose.return_speed, by));
    pose.return_speed = delta(pose.return_speed, scaled(by, v / length));
    pose.reshape(next, safe);
}
// When a straight chain ends at a wall, pairwise normal corrections can
// cancel one another. Check the settled contours against the whole chain.
bool intersects(const DropPose& a, const DropPose& b) {
    constexpr float clearance = 1.6f;
    if (a.contour.bounds().inset(-clearance).clipped(b.contour.bounds()).empty())
        return false;
    auto d = delta(b.anchor, a.anchor);
    auto overlap = [&](P axis) { return support(a.contour, axis) + support(b.contour, scaled(axis, -1)) > -clearance; };
    if (!overlap({std::copysign(1.f, d.x), 0}) || !overlap({0, std::copysign(1.f, d.y)}))
        return false;
    const auto length = norm(d);
    return length < .001f || overlap(scaled(d, 1 / length));
}
void slide_blocked(std::span<DropBody> drops, Box safe) {
    std::vector<DropBody*> order;
    order.reserve(drops.size());
    for (auto& body : drops)
        order.push_back(&body);
    auto margin = [&](const DropBody& body) {
        auto p = body.home;
        return std::min({p.x - safe.x, safe.x + safe.w - p.x, p.y - safe.y, safe.y + safe.h - p.y}) - body.pose.radius;
    };
    std::ranges::sort(order, [&](auto* a, auto* b) {
        if (a->priority != b->priority)
            return a->priority > b->priority;
        if (a->constrained != b->constrained)
            return a->constrained;
        const auto ma = margin(*a), mb = margin(*b);
        return ma != mb ? ma < mb : a->id < b->id;
    });
    for (size_t index = 1; index < order.size(); ++index) {
        auto& body = *order[index];
        auto clear = [&](const DropPose& trial) {
            for (size_t j = 0; j < index; ++j)
                if (intersects(trial, order[j]->pose))
                    return false;
            return true;
        };
        if (clear(body.pose))
            continue;
        const auto origin = body.pose.anchor;
        float cost = std::numeric_limits<float>::infinity();
        P best{};
        auto trial = body.pose;
        // Probe tangents and diagonals from the jammed contact, then
        // bisect the first free interval. The closest free side wins,
        // using the preceding position to retain direction at a tie.
        const float step = std::clamp(trial.radius * .25f, 4.f, 12.f);
        for (int i = 0; i < 16; ++i) {
            const float angle = i * std::numbers::pi_v<float> / 8;
            P dir{std::cos(angle), std::sin(angle)};
            if (std::abs(dir.x) < 1.e-5f)
                dir.x = 0;
            if (std::abs(dir.y) < 1.e-5f)
                dir.y = 0;
            Travel bounds(body, safe, dir);
            const auto cap = [](float d, float component) {
                return component == 0 ? std::numeric_limits<float>::infinity() : d / std::abs(component);
            };
            auto limit = std::min(cap(bounds.limit.x, dir.x), cap(bounds.limit.y, dir.y));
            auto free_at = [&](float t) {
                trial.reshape(plus(origin, scaled(dir, t)), safe);
                return clear(trial);
            };
            for (float lo = 0; lo < limit && lo * lo < cost; lo += step) {
                float hi = std::min(limit, lo + step);
                if (!free_at(hi))
                    continue;
                for (unsigned k = 0; k < 8; ++k) {
                    auto mid = (lo + hi) * .5f;
                    if (free_at(mid))
                        hi = mid;
                    else
                        lo = mid;
                }
                auto by = scaled(dir, hi);
                auto previous = delta(plus(origin, by), body.previous);
                auto score = hi * hi + .18f * dot(previous, previous);
                if (score < cost) {
                    cost = score;
                    best = by;
                }
                break;
            }
        }
        if (std::isfinite(cost))
            move(body, best, safe);
    }
}
bool separate(DropBody& a, DropBody& b, Box safe) {
    constexpr float gap = 2.f;
    const auto& left = a.pose.contour;
    const auto& right = b.pose.contour;
    if (left.bounds().inset(-gap).clipped(right.bounds()).empty())
        return false;
    auto difference = delta(b.pose.anchor, a.pose.anchor);
    if (norm(difference) < .001f)
        difference = delta(b.previous, a.previous);
    if (norm(difference) < .001f)
        difference = {1, 0};
    auto normal = scaled(difference, 1 / norm(difference));
    struct Response {
        float cost = std::numeric_limits<float>::infinity();
        P a{}, b{};
    };
    Response best;
    auto nearby = [&](P n) {
        auto opposite = scaled(n, -1);
        auto depth = support(left, n) + support(right, opposite) + gap;
        if (depth <= .012f)
            return false;
        Travel first(a, safe, opposite), second(b, safe, n);
        if (a.priority > b.priority)
            first.available = 0;
        if (b.priority > a.priority)
            second.available = 0;
        if (first.available + second.available < depth - .001f)
            return true;
        const float ar = a.pose.radius, br = b.pose.radius;
        // In the absence of a driver, split a correction by inverse area.
        auto amount = depth * br * br / (ar * ar + br * br);
        amount = std::min(first.available, std::max(amount, depth - second.available));
        const auto one = first.movement(opposite, amount);
        const auto two = second.movement(n, depth - amount);
        const auto cost = dot(one, one) + dot(two, two);
        if (cost < best.cost)
            best = {cost, one, two};
        return true;
    };
    if (!nearby(normal))
        return false;
    // A wall may block the contact normal. Slide the pinned neighbour in
    // whichever direction along the rim needs the least extra travel.
    const float sx = std::copysign(1.f, normal.x), sy = std::copysign(1.f, normal.y);
    if (!nearby({sx, 0}) || !nearby({0, sy}))
        return false;
    if (!std::isfinite(best.cost)) {
        nearby({-sx, 0});
        nearby({0, -sy});
    }
    if (!std::isfinite(best.cost))
        return false;
    move(a, best.a, safe);
    move(b, best.b, safe);
    return true;
}
}  // namespace

float drop_reach(const DropPose& pose, P direction) {
    const auto length = norm(direction);
    if (length < .001f || !pose.contour.count)
        return pose.radius;
    auto n = scaled(direction, 1 / length);
    return std::max(0.f, support(pose.contour, n) - dot(pose.anchor, n));
}
void separate_drops(std::span<DropBody> bodies, Box safe) {
    if (bodies.size() < 2 || safe.empty())
        return;
    // A displaced neighbour may contact a third handle. Alternate the sweep
    // so that chains at either end settle without privileging map order.
    const auto passes = std::min<size_t>(32, 6 + bodies.size() * 3);
    for (size_t pass = 0; pass < passes; ++pass) {
        bool changed = false;
        for (size_t i = 0; i < bodies.size(); ++i)
            for (size_t j = i + 1; j < bodies.size(); ++j) {
                auto index = [&](size_t k) { return pass % 2 ? bodies.size() - 1 - k : k; };
                changed |= separate(bodies[index(i)], bodies[index(j)], safe);
            }
        if (!changed)
            return;
    }
    slide_blocked(bodies, safe);
}
}  // namespace retas::studio
