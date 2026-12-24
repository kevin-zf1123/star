#include "pressure_ir.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace retas::studio {
namespace {
constexpr double db = std::numbers::ln10 / 20.;
constexpr double knee_gain = .7079457843841379;  // 10^(-3/20)
double integral(double prior, double a, double b, double dt, double rate) {
    if (dt <= 0)
        return prior;
    const auto u = dt * rate;
    const auto mass = -std::expm1(-u) / rate;
    // Integrate a linear ramp against exp(-rate * age) exactly. The
    // series avoids subtracting almost equal values at short intervals.
    const auto ramp = u < 1e-4 ? dt * (.5 - u / 6 + u * u / 24) : (1 - mass / dt) / rate;
    return std::exp(-u) * prior + a * mass + (b - a) * ramp;
}
}  // namespace
double PressureIRSettings::gain(double age) const {
    age = std::max(0., age);
    return std::exp(-db * (3 * std::min(1., age / knee) + slope * std::max(0., age - knee)));
}
PressureIR::PressureIR(PressureIRSettings settings)
    : settings_(settings), slow_(3 * db / settings.knee), fast_(settings.slope * db) {
    if (!(settings.knee >= .01 && settings.knee <= 10 && settings.slope >= 1 && settings.slope <= 100))
        throw std::invalid_argument("ir.invalid");
}
PressureIR::Node PressureIR::advance(Node previous, double time, double pressure) const {
    const auto dt = time - previous.time;
    return {time, pressure, integral(previous.slow, previous.value, pressure, dt, slow_),
            integral(previous.fast, previous.value, pressure, dt, fast_)};
}
void PressureIR::push(double time, double pressure) {
    if (!std::isfinite(time) || !std::isfinite(pressure))
        return;
    pressure = std::clamp(pressure, 0., 1.);
    if (window_.empty()) {
        first_ = time;
        window_.push_back({time, pressure});
    } else if (time <= window_.back().time) {
        // A coalesced pressure edge owns no additional elapsed time.
        window_.back().value = pressure;
    } else {
        window_.push_back(advance(window_.back(), time, pressure));
        while (window_.size() > 1 && window_[1].time <= time - settings_.knee)
            window_.pop_front();
    }
}
PressureIR::Node PressureIR::at(double time) const {
    const auto& latest = window_.back();
    if (time >= latest.time)
        return advance(latest, time, latest.value);
    auto next = std::ranges::upper_bound(window_, time, {}, &Node::time);
    if (next == window_.begin())
        return window_.front();
    const auto& before = *std::prev(next);
    return advance(before, time,
                   std::lerp(before.value, next->value, (time - before.time) / (next->time - before.time)));
}
double PressureIR::value(double now) const {
    if (!settings_.enabled || window_.empty() || !std::isfinite(now))
        return last();
    now = std::max(now, window_.back().time);
    const auto age = now - first_;
    if (age <= 1.e-9)
        return last();
    double sum = at(now).slow;
    double total = -std::expm1(-slow_ * std::min(age, settings_.knee)) / slow_;
    if (age > settings_.knee) {
        // Slow integral over the entire gesture, minus its delayed part,
        // plus the same delayed history evaluated at the faster decay.
        const auto delayed = at(now - settings_.knee);
        sum += knee_gain * (delayed.fast - delayed.slow);
        total += knee_gain * (-std::expm1(-fast_ * (age - settings_.knee))) / fast_;
    }
    return std::clamp(sum / total, 0., 1.);
}
void JoinSignal::push(const brush::Sample& input) {
    auto q = input;
    if (last) {
        const auto distance = std::hypot(q.x - last->x, q.y - last->y);
        velocity = std::clamp(q.time_ns > last->time_ns ? distance * 1e6 / (8 * double(q.time_ns - last->time_ns))
                                                        : distance / 20.,
                              0., 1.);
        q.time_ns = std::max(last->time_ns, q.time_ns);
    } else
        seed = std::uint32_t(q.time_ns) | 1u;
    pressure.push(double(q.time_ns) * 1e-9, q.pressure);
    last = q;
}
JointLineSettings JoinSignal::evaluate(const StrokeOptions& options, double hold_seconds) const {
    auto settings = options.joint;
    if (!last || (!settings.correct_join && !settings.pair_endpoints))
        return settings;
    const auto force = pressure.value(double(last->time_ns) * 1e-9 + std::max(0., hold_seconds));
    const auto altitude =
        std::round(std::clamp(90. - std::max(std::abs(last->tilt_x), std::abs(last->tilt_y)), 0., 90.)) / 90.;
    auto random = seed;
    for (const auto& [param, effect] : options.join_controls) {
        if (!effect.flags)
            continue;
        const auto factor = effect.apply(1, force, altitude, velocity, random);
        if (!std::isfinite(factor))
            continue;
        switch (param) {
        case JoinParameter::Gap:
            settings.gap_mm = std::clamp(settings.gap_mm * factor, 0., 10.);
            settings.gap_px = int(std::round(std::clamp(settings.gap_px * factor, 0., 100.)));
            break;
        case JoinParameter::Distance:
            settings.correction_mm = std::clamp(settings.correction_mm * factor, .01, 50.);
            settings.correction_px = int(std::round(std::clamp(settings.correction_px * factor, 1., 512.)));
            break;
        case JoinParameter::Weight:
            settings.endpoint_weight = std::clamp(settings.endpoint_weight * factor, 1., 32.);
            break;
        }
    }
    return settings;
}
}  // namespace retas::studio
