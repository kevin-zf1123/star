#pragma once

#include "retas/brush/engine.hpp"
#include <deque>
#include <optional>
#include <span>

namespace retas::brush::input {
// Stores the real input clock independently of the number of dabs emitted.
class Filter {
    const Style& style_;
    ContactSource device_;
    double zoom_{}, window_{}, previous_pressure_{}, prior_pressure_{};
    std::deque<Sample> records_;
    std::deque<std::uint64_t> times_;
    std::optional<Sample> previous_, older_;
    bool history_{};
    Sample raw_{};
    void adapt();
    Sample process(Sample);

public:
    Filter(const Style&, ContactSource, double zoom);
    Sample feed(Sample);
    std::vector<Sample> release();
    double window() const { return window_; }
};
// Non-pressure input can express a flick using the original distance from
// each retained point to the endpoint. The adjustment never moves a knot.
std::size_t flick_points(const Stroke&);
void finish_flick(std::span<Sample>, std::size_t points);
}  // namespace retas::brush::input
