#pragma once
#include "retas/brush/engine.hpp"

namespace retas::brush {
double pixels_in(double amount, int unit, double dpi);
struct Taper {
    static bool enabled(const Style&);
    explicit Taper(const Style&, double dpi);
    void measure(std::span<const double> cumulative);
    double value(double position) const;
    double effect(Channel c, double amount) const;
    void widths(NativeSpan&, double start, double finish) const;
    double stable_until{};

private:
    std::array<double, std::size_t(Channel::Count)> minimum{};
    double requested_in{}, requested_out{}, in{}, out{}, length{};
    bool speed{}, ratio{}, fade{};
};
}  // namespace retas::brush
