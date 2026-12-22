#pragma once
#include "retas/brush/pressure.hpp"
#include <bit>
#include <cmath>
#include <array>

namespace retas::brush {
namespace curve_detail {
constexpr double graph_epsilon = 1.e-8;
inline Point middle(Point a, Point b) {
    return {(a.x + b.x) * .5, (a.y + b.y) * .5};
}
inline double linear(Point a, Point b, double x) {
    return std::abs(b.x - a.x) <= graph_epsilon ? a.y : a.y + (x - a.x) * (b.y - a.y) / (b.x - a.x);
}
struct Section {
    Point a, c, b;
    double k, l;
    Section(Point start, Point control, Point end)
        : a(start), c(control), b(end), k(a.x - 2 * c.x + b.x), l(2 * (c.x - a.x)) {}
    double value(double x) const {
        const double m = a.x - x;
        double roots[2]{-1, -1};
        if (std::abs(k) <= graph_epsilon) {
            if (std::abs(l) > graph_epsilon)
                roots[0] = -m / l;
        } else {
            auto delta = l * l - 4 * k * m;
            if (delta >= -graph_epsilon) {
                auto r = delta > graph_epsilon ? std::sqrt(delta) : 0.;
                roots[0] = -(l + r) / (2 * k);
                roots[1] = -(l - r) / (2 * k);
            }
        }
        for (auto t : roots)
            if (t >= 0 && t < 1)
                return (1 - t) * (1 - t) * a.y + 2 * t * (1 - t) * c.y + t * t * b.y;
        return linear(a, b, x);
    }
};
}  // namespace curve_detail
// The saved pressure on a drawing is already calibrated. The composed
// lookup must also recognize that signal during filtered or vector playback.
class DiameterTable {
    static constexpr std::size_t n = PressureCurve::grid;
    Graph curve_;
    double minimum_{};
    std::array<float, n + 1> sensor_;
    std::array<double, n + 1> factors_;
    struct Entry {
        float sensor{-1};
        std::uint16_t index{};
    };
    std::array<Entry, 4 * n> response_{};
    std::array<std::uint16_t, n + 1> section_at_{};
    static std::size_t key(float v) { return (std::bit_cast<std::uint32_t>(v) * 0x9e3779b9u) >> 18; }
    std::vector<curve_detail::Section> sections_;

public:
    DiameterTable(const Dynamics& size, const PressureCurve& device);
    bool matches(const Dynamics&, const PressureCurve&) const;
    double calibrated(double pressure) const;
    double raw(float pressure) const;
    static std::shared_ptr<const DiameterTable> prepare(const Dynamics&, const PressureCurve&);
};

class Response {
    struct Axis {
        const Graph* graph{};
        double base{}, gain{}, constant{1};
        bool enabled{}, linear{};
        void prepare(const Graph&, double minimum, double span);
        double read(double value) const;
    };
    struct Plan {
        Axis pressure, tilt, speed;
        bool random{}, enabled{};
        double minimum{};
    };
    std::array<Plan, std::size_t(Channel::Count)> inputs_;
    std::shared_ptr<const DiameterTable> size_;

public:
    void prepare(const Style&, const PressureCurve* device);
    double apply(Channel, double, const Sample&, double speed, std::uint32_t& seed) const;
};
}  // namespace retas::brush
