#pragma once
#include "retas/studio/gesture.hpp"
#include <deque>

namespace retas::studio {
struct PressureIRSettings {
    double knee{3.}, slope{20.};  // seconds to -3 dB, then dB per second
    bool enabled{true}, log_time{}, log_amplitude{};
    bool operator==(const PressureIRSettings&) const = default;
    double gain(double age) const;
};

// Pressure varies linearly between device samples and stays constant while
// the pen is still. Integrals use acquisition time in seconds.
class PressureIR {
    struct Node {
        double time{}, value{}, slow{}, fast{};
    };
    PressureIRSettings settings_;
    double slow_{}, fast_{}, first_{};
    std::deque<Node> window_;
    Node advance(Node previous, double time, double pressure) const;
    Node at(double time) const;

public:
    explicit PressureIR(PressureIRSettings settings = {});
    void push(double time, double pressure);
    double value(double now) const;
    double last() const { return window_.empty() ? 0. : window_.back().value; }
    double elapsed() const { return window_.empty() ? 0. : window_.back().time - first_; }
    std::size_t retained() const { return window_.size(); }
};

struct JoinSignal {
    PressureIR pressure;
    std::optional<brush::Sample> last;
    double velocity{};
    std::uint32_t seed{};
    explicit JoinSignal(PressureIRSettings settings = {}) : pressure(settings) {}
    void push(const brush::Sample&);
    JointLineSettings evaluate(const StrokeOptions&, double hold_seconds = 0) const;
};
}  // namespace retas::studio
