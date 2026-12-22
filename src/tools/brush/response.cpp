#include "response.hpp"
#include "retas/brush/csp_path.hpp"
#include <algorithm>
#include <cmath>

namespace retas::brush {
DiameterTable::DiameterTable(const Dynamics& d, const PressureCurve& sensor)
    : curve_(d.pressure), minimum_(d.minimum), sensor_(sensor.lut) {
    const auto& p = curve_.points;
    if (p.size() >= 3 && p.size() <= 65536) {
        auto a = p.front();
        sections_.reserve(p.size() - 2);
        for (std::size_t i = 1; i + 1 < p.size(); ++i) {
            auto b = i + 2 == p.size() ? p.back() : curve_detail::middle(p[i], p[i + 1]);
            sections_.emplace_back(a, p[i], b);
            a = b;
        }
    }
    // Store exact calibrated responses and the first possible curve section
    // for off-grid and stabilized samples. A hash collision costs a curve
    // evaluation. It must never round two diameters to the same value.
    std::size_t piece = 0;
    for (std::size_t i = 0; i <= n; ++i) {
        while (piece + 1 < sections_.size() && double(i) / n > sections_[piece].b.x)
            ++piece;
        section_at_[i] = std::uint16_t(piece);
    }
    for (std::size_t i = 0; i <= n; ++i) {
        const auto pressure = sensor_[i];
        if (!(pressure >= 0 && pressure <= 1))
            throw std::invalid_argument("pressure.invalid");
        factors_[i] = calibrated(pressure);
        response_[key(pressure)] = {pressure, std::uint16_t(i)};
    }
}
bool DiameterTable::matches(const Dynamics& d, const PressureCurve& device) const {
    return d.minimum == minimum_ &&
           std::ranges::equal(curve_.points, d.pressure.points,
                              [](Point a, Point b) { return a.x == b.x && a.y == b.y; }) &&
           sensor_ == device.lut;
}
std::shared_ptr<const DiameterTable> DiameterTable::prepare(const Dynamics& d, const PressureCurve& device) {
    // Two slots let a double brush alternate primary and secondary sizes.
    static thread_local std::array<std::shared_ptr<const DiameterTable>, 2> prepared;
    for (auto& entry : prepared)
        if (entry && entry->matches(d, device))
            return entry;
    auto next = std::make_shared<const DiameterTable>(d, device);
    prepared[1] = std::move(prepared[0]);
    prepared[0] = next;
    return next;
}
double DiameterTable::raw(float value) const {
    if (!(value > 0))
        return factors_.front();
    if (value >= 1)
        return factors_.back();
    auto offset = value * n;
    auto i = std::size_t(offset);
    if (offset == float(i))
        return factors_[i];
    // Interpolating the two diameters would change the nonlinear response.
    return calibrated(std::lerp(sensor_[i], sensor_[i + 1], offset - float(i)));
}
double DiameterTable::calibrated(double value) const {
    if (value >= 0 && value <= 1) {
        const auto& slot = response_[key(float(value))];
        if (value == slot.sensor)
            return factors_[slot.index];
        if (!sections_.empty()) {
            auto k = std::size_t(section_at_[std::size_t(value * n)]);
            while (k + 1 < sections_.size() && value > sections_[k].b.x)
                ++k;
            return minimum_ + (1. - minimum_) * sections_[k].value(value);
        }
    }
    return minimum_ + (1. - minimum_) * curve_.value(value);
}
void Response::Axis::prepare(const Graph& g, double low, double scale) {
    if (g.points.empty())
        return;
    base = low;
    gain = scale;
    if (!scale || g.points.size() == 1 ||
        std::ranges::all_of(g.points, [&](Point item) { return item.y == g.points.front().y; })) {
        constant = low + scale * (g.points.size() == 1 ? 0. : g.points.front().y);
        enabled = constant != 1.;
        return;
    }
    enabled = true;
    graph = &g;
    linear =
        g.points.size() == 2 && g.points[0].x == 0 && g.points[0].y == 0 && g.points[1].x == 1 && g.points[1].y == 1;
}
double Response::Axis::read(double input) const {
    if (!graph)
        return constant;
    return base + gain * (linear ? input : graph->value(input));
}
void Response::prepare(const Style& style, const PressureCurve* device) {
    // The preview editor can rebind an existing response to another
    // preset. Do not keep graph addresses from the previous Style.
    inputs_ = {};
    size_.reset();
    for (std::size_t i = 0; i < inputs_.size(); ++i) {
        const auto& d = style.dynamics[i];
        auto& slot = inputs_[i];
        if (d.flags & 16)
            slot.pressure.prepare(d.pressure, d.minimum, 1. - d.minimum);
        if (d.flags & 32)
            slot.tilt.prepare(d.tilt, d.tilt_min, double(float(d.tilt_max) - float(d.tilt_min)));
        if (d.flags & 64)
            slot.speed.prepare(d.speed, d.speed_min, 1. - d.speed_min);
        slot.random = d.flags & 128;
        slot.minimum = d.random_min;
        slot.enabled = slot.pressure.enabled || slot.tilt.enabled || slot.speed.enabled || slot.random;
    }
    auto& size = inputs_[std::size_t(Channel::Size)].pressure;
    if (size.graph && !size.linear) {
        static const PressureCurve plain;
        size_ = DiameterTable::prepare(style.control(Channel::Size), device ? *device : plain);
    }
}
double Response::apply(Channel c, double base, const Sample& q, double velocity, std::uint32_t& seed) const {
    auto& p = inputs_[std::size_t(c)];
    if (!p.enabled)
        return base;
    if (p.pressure.enabled)
        base *= c == Channel::Size && size_ ? size_->calibrated(q.pressure) : p.pressure.read(q.pressure);
    if (p.tilt.enabled) {
        auto degrees = std::round(std::clamp(90 - std::max(std::abs(q.tilt_x), std::abs(q.tilt_y)), 0., 90.));
        base *= p.tilt.read(degrees / 90.);
    }
    if (p.speed.enabled)
        base *= p.speed.read(velocity);
    if (p.random) {
        auto r = csp504::random_fraction(seed);
        if (p.minimum != 1.)
            base *= p.minimum + (1. - p.minimum) * r;
    }
    return base;
}
}  // namespace retas::brush
