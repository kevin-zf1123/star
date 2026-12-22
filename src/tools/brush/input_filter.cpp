#include "input_filter.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
namespace retas::brush::input {
namespace {
double distance(const Sample& a, const Sample& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}
bool pressure_sensitive(const Style& s) {
    return std::ranges::any_of(s.dynamics, [](const auto& d) { return d.flags & 16; });
}
}  // namespace
Filter::Filter(const Style& style, ContactSource device, double zoom) : style_(style), device_(device), zoom_(zoom) {
    const int f = style_.stabilization;
    window_ = f < 3 ? f : std::clamp(std::min(f, style_.flick) / 2, 2, 15);
}
void Filter::adapt() {
    const auto f = double(style_.stabilization);
    if (style_.stabilize_by_speed && !style_.adaptive_window && f >= 3) {
        if (records_.size() > 1) {
            const auto ref = 100. + 2 * f;
            const auto e = (ref - distance(records_[0], records_[1])) / ref;
            window_ = std::clamp(window_ + (e > 0 ? .5 : 1.) * e, 2., f);
        }
        return;
    }
    if (!style_.stabilize_by_speed || !style_.adaptive_window || device_ != ContactSource::Tablet || f > 30) {
        if (window_ < f)
            window_ = std::min(f, window_ + std::min(.5, (f - window_ + 1) / f));
        else
            window_ = f;
        return;
    }
    // A wide window is most useful on a slow, straight drag. A loop can
    // return to its start, so measure the diagonal of the entire trace.
    double left = records_[0].x, top = records_[0].y, right = left, bottom = top, total{};
    unsigned steps{};
    std::size_t used = 1;
    for (; used < std::min<std::size_t>(30, records_.size()); ++used) {
        const auto& p = records_[used];
        if (p.pressure <= 0)
            break;
        const auto d = distance(records_[used - 1], p);
        if (d > 0) {
            total += d;
            ++steps;
        }
        left = std::min(left, p.x);
        right = std::max(right, p.x);
        top = std::min(top, p.y);
        bottom = std::max(bottom, p.y);
    }
    if (!steps) {
        window_ = std::min(window_, double(used));
        return;
    }
    const auto mean = total / steps;
    auto target = f;
    if (mean < 2.5) {
        const auto diagonal = std::hypot(right - left + 1e-8, bottom - top + 1e-8);
        target = std::max(f, std::trunc(20 * (2.5 - mean) * diagonal / total));
    }
    window_ += std::clamp(target - window_, -.25, .25);
    window_ = std::min({window_, double(used), 100.});
}
Sample Filter::process(Sample q) {
    if (records_.size() >= 1000)
        records_.pop_back();
    while (!records_.empty() && q.time_ns > records_.back().time_ns &&
           q.time_ns - records_.back().time_ns > 1'000'000'000)
        records_.pop_back();
    records_.push_front(q);
    adapt();
    if (window_ > 1) {
        double x{}, y{}, p{};
        for (std::size_t i = 0; i < window_; ++i) {
            const auto& raw = records_[std::min(i, records_.size() - 1)];
            const auto weight = std::min(1., window_ - i);
            x += raw.x * weight;
            y += raw.y * weight;
            p += raw.pressure * weight;
        }
        q.x = x / window_;
        q.y = y / window_;
        q.pressure = p / window_;
    }
    if (device_ == ContactSource::Tablet && previous_) {
        if (style_.flick > 0)
            q.pressure = std::max(q.pressure, previous_->pressure - 1. / style_.flick);
        if (q.pressure <= 0 && previous_->pressure - q.pressure > 1e-8) {
            const auto k = previous_->pressure / (previous_->pressure - q.pressure);
            q.x = std::lerp(previous_->x, q.x, k);
            q.y = std::lerp(previous_->y, q.y, k);
        }
    }
    q.pressure = std::clamp(q.pressure, 0., 1.);
    const auto clock = q.time_ns;
    q.velocity = 0;
    if (!previous_) {
        history_ = style_.adjust_velocity && device_ != ContactSource::Pointer && clock;
        if (history_)
            times_.push_back(clock);
    } else if (history_) {
        const auto first = times_.front();
        if (clock > first && clock >= times_.back()) {
            const auto window = std::max(2, style_.stabilization / 2);
            if (times_.back() < clock) {
                if (times_.size() >= std::size_t(window))
                    times_.pop_front();
                times_.push_back(clock);
            }
            // Measure both legs of a reversal. A chord across the last two
            // steps would report zero speed at a fast out-and-back turn.
            const double travel = distance(q, *previous_) + (older_ ? distance(*previous_, *older_) : 0.);
            const double milliseconds = double(clock - first) / 1e6;
            q.velocity = std::min(1., zoom_ * .125 * travel * times_.size() / milliseconds);
        }
    } else {
        const double base = device_ == ContactSource::Tablet ? 20. : 100.;
        q.velocity = std::min(1., zoom_ * distance(q, *previous_) / base);
    }
    older_ = previous_;
    previous_ = q;
    return q;
}
Sample Filter::feed(Sample q) {
    raw_ = q;
    if (device_ == ContactSource::Tablet && q.pressure <= 0 && prior_pressure_ - previous_pressure_ > .02)
        q.pressure = std::clamp(2 * previous_pressure_ - prior_pressure_, -.2, 0.);
    prior_pressure_ = previous_pressure_;
    previous_pressure_ = raw_.pressure;
    return process(q);
}
std::vector<Sample> Filter::release() {
    std::vector<Sample> tail;
    if (!previous_)
        return tail;
    if (device_ != ContactSource::Tablet || raw_.pressure > 0) {
        if (distance(*previous_, raw_) > 0) {
            raw_.velocity = previous_->velocity;
            tail.push_back(raw_);
        }
        return tail;
    }
    // Drain only the samples still represented by the pressure and motion
    // window. A release never schedules fake hardware events or sleeps.
    while (previous_->pressure > 0) {
        const auto a = older_.value_or(*previous_), b = *previous_;
        const auto step = process(raw_);
        const auto dx = step.x - b.x, dy = step.y - b.y;
        const auto ux = b.x - a.x, uy = b.y - a.y;
        const auto length2 = dx * dx + dy * dy;
        const auto epsilon = style_.flick ? std::max(.5, 2. - .04 * (style_.flick + window_)) : 2.;
        if (dx * ux + dy * uy < 0 || length2 == 0 || (length2 <= epsilon * epsilon && length2 < ux * ux + uy * uy))
            break;
        tail.push_back(step);
    }
    return tail;
}
std::size_t flick_points(const Stroke& line) {
    const auto& style = *line.style;
    if (!line.input_zoom || !style.flick || line.device == ContactSource::Tablet ||
        (!pressure_sensitive(style) && !(style.dual_enabled && style.dual && pressure_sensitive(*style.dual))))
        return 0;
    if (line.device == ContactSource::Pointer)
        return 3;
    auto n = std::min(3 + style.stabilization / 2, 5);
    return n + std::size_t(style.flick) * style.stabilization / 1000;
}
void finish_flick(std::span<Sample> input, std::size_t points) {
    if (!points || input.size() < 2)
        return;
    const auto n = std::min(input.size() - 1, points);
    double distance_to_end{}, window{};
    for (std::size_t j = 1; j <= n; ++j)
        window += distance(input[input.size() - 1 - j], input[input.size() - j]);
    for (std::size_t j = 0; j < n; ++j) {
        const auto at = input.size() - 1 - j;
        if (j)
            distance_to_end += distance(input[at], input[at + 1]);
        const auto phase = window > 1e-8 ? distance_to_end / window : 0.;
        input[at].pressure *= std::sin(.5 * std::numbers::pi * phase);
    }
}
}  // namespace retas::brush::input
