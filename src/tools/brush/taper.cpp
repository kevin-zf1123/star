#include "taper.hpp"
#include "retas/brush/csp_path.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace retas::brush {
double pixels_in(double amount, int unit, double dpi) {
    constexpr double per_inch[]{1, 2.54, 25.4, 1, 6, 72, 101.6, 72.28114285714285, 67.57116254322958};
    if (unit < 0 || unsigned(unit) >= std::size(per_inch) || !std::isfinite(dpi) || dpi <= 0)
        throw std::invalid_argument("Brush unit");
    return amount * (unit == 0 ? 1 : dpi / per_inch[unit]);
}
bool Taper::enabled(const Style& s) {
    return !s.taper.empty() && (s.end || (s.start && s.taper_type != 2));
}
Taper::Taper(const Style& s, double dpi) : speed(s.taper_speed), ratio(s.taper_type == 1), fade(s.taper_type == 2) {
    constexpr int source[]{1001, 1021, 1011, 1051, 1041, 1082, 1084, 112, 1093, 1100, 1104, 1106, 1108, 1132, 1134};
    static_assert(std::size(source) == std::size_t(Channel::Count));
    for (std::size_t i = 0; i < minimum.size(); ++i) {
        auto it = s.taper.find(source[i]);
        minimum[i] = it == s.taper.end() ? 1. : std::clamp(it->second, 0., 1.);
    }
    auto request = [&](double percent, double amount, int unit) {
        auto v = ratio ? std::clamp(percent, 0., 1.) : std::max(0., pixels_in(amount, unit, dpi));
        if (!std::isfinite(v))
            throw std::invalid_argument("Brush taper length");
        return v;
    };
    if (s.start && !fade)
        requested_in = request(s.start_ratio, s.start_length, s.start_unit);
    if (s.end)
        requested_out = request(s.end_ratio, s.end_length, s.end_unit);
}
void Taper::measure(std::span<const double> cumulative) {
    length = cumulative.back();
    in = ratio ? length * requested_in : requested_in;
    out = ratio ? length * requested_out : requested_out;
    stable_until = length;
    if (fade)
        return;
    // A longer path may rescale both envelopes. Once they no longer overlap,
    // only the trailing distance can depend on the next packet, except when
    // the beginning is itself expressed as a fraction of the final length.
    if ((ratio && requested_in > 0) || length < in + out)
        stable_until = -1;
    else
        stable_until = length - out;
    const auto spans = cumulative.size() - 1;
    if (speed && spans) {
        auto limit = [&](double requested, bool end) {
            const auto count = std::max(1., std::floor(requested * .04));
            if (count > double(spans)) {
                if (!end)
                    stable_until = -1;
                return requested;
            }
            const auto n = std::size_t(count);
            return std::min(requested, end ? length - cumulative[spans - n] : cumulative[n]);
        };
        in = limit(in, false);
        out = limit(out, true);
    }
    if (length < in + out) {
        const auto scale = length / (in + out);
        in *= scale;
        out *= scale;
    }
}
double Taper::value(double position) const {
    if (fade)
        return out > 0 ? std::clamp(1 - position / out, 0., 1.) : 1.;
    auto smooth = [](double t) { return std::sin(std::clamp(t, 0., 1.) * std::numbers::pi / 2); };
    if (in > .5 && position < in)
        return smooth(position / in);
    if (out > .5 && position > length - out)
        return smooth((length - position) / out);
    return 1.;
}
double Taper::effect(Channel c, double amount) const {
    const auto floor = minimum[std::size_t(c)];
    return floor + (1 - floor) * amount;
}
void Taper::widths(NativeSpan& span, double start, double finish) const {
    if (minimum[std::size_t(Channel::Size)] == 1 || !(finish > start))
        return;
    if (!fade && start >= in && finish <= length - out)
        return;
    const auto a = std::bit_cast<float>(span.width.front().scale_bits);
    const auto b = std::bit_cast<float>(span.width.back().scale_bits);
    const csp504::Quadratic curve{{span.x0 / 16., span.y0 / 16.},
                                  {span.control_x / 16., span.control_y / 16.},
                                  {span.x1 / 16., span.y1 / 16.}};
    // Bake the width envelope once into editable native nodes, including
    // interior extrema on a long span. Other channels remain material data.
    auto width = [&](double t, double pos) {
        return std::bit_cast<std::uint32_t>(
            float(std::lerp(double(a), double(b), t) * effect(Channel::Size, value(pos))));
    };
    span.width.front().scale_bits = width(0, start);
    span.width.back().scale_bits = width(1, finish);
    auto add = [&](double pos) {
        if (pos <= start || pos >= finish)
            return;
        auto t = float(csp504::at_distance(curve, finish - start, pos - start).t);
        if (!(t > 0 && t < 1))
            return;
        const auto key = std::bit_cast<std::uint32_t>(t);
        auto next = std::ranges::lower_bound(span.width, key, {}, &WidthKey::parameter_bits);
        if (next != span.width.end() && next->parameter_bits != key)
            span.width.insert(next, {0, key, width(t, pos)});
    };
    for (int i = 1; i <= 4; ++i) {
        if (in > .5)
            add(in * i / 4);
        if (fade)
            add(out * i / 4);
        else if (out > .5)
            add(length - out * i / 4);
    }
}
} // namespace retas::brush
