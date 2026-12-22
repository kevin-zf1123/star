#include "retas/pressure_setting.hpp"
#include "retas/numeric.hpp"
#include "retas/raster_stroke_session.hpp"
#include <algorithm>
#include <bit>
#include <stdexcept>

namespace retas {
namespace {
using numeric_detail::binary64;
int short_value(double v) {
    const auto rounded = legacy_rt_double_to_int(v);
    if (!rounded)
        throw std::invalid_argument("Pressure curve numeric conversion failed");
    return std::bit_cast<std::int16_t>(std::uint16_t(*rounded));
}
PressureControlPoint interpolate(const PressureSetting& s, double t) {
    std::array<std::array<double, 2>, 4> work{};
    for (int i = 0; i < s.count; ++i)
        work[i] = {double(s.points[i].x), double(s.points[i].y)};
    const double u = binary64(1 - t);
    for (int n = s.count - 1; n > 0; --n)
        for (int i = 0; i < n; ++i)
            for (unsigned c = 0; c < 2; ++c)
                work[i][c] = binary64(binary64(u * work[i][c]) + binary64(t * work[i + 1][c]));
    return {short_value(work[0][0]), short_value(work[0][1])};
}
template <class F>
RasterStrokeSessionResult mapped(F&& action, const PressureSetting& s, double raw, PressureInputSource source) {
    try {
        return action(remap_pressure(s, raw, source));
    } catch (const std::exception& e) {
        RasterStrokeSessionResult result;
        result.handled = false;
        result.error = e.what();
        return result;
    }
}
}  // namespace
PressureSetting::PressureSetting() {
    for (unsigned i = 0; i < table.size(); ++i)
        table[i] = std::uint8_t(i);
}
PressureSetting rebuild_pressure_setting(PressureSetting s) {
    if (s.count < 2 || s.count > 4)
        throw std::invalid_argument("Pressure curve requires2..4 active points");
    for (int i = 0; i < s.count; ++i)
        if (s.points[i].x < 0 || s.points[i].x > 255 || s.points[i].y < 0 || s.points[i].y > 255)
            throw std::invalid_argument("Active pressure coordinates must be in0..255");
    for (unsigned i = 0; i < s.table.size(); ++i)
        s.table[i] = std::uint8_t(i);
    const auto first = s.points[0], last = s.points[s.count - 1];
    for (int x = 0; x < first.x; ++x)
        s.table[x] = std::uint8_t(first.y);
    if (s.count == 2) {
        const double slope = last.x == first.x ? 0 : binary64(double(last.y - first.y) / double(last.x - first.x));
        const int intercept = short_value(binary64(first.y - binary64(first.x * slope)));
        for (int x = first.x; x < last.x; ++x) {
            const int y = short_value(binary64(binary64(x * slope) + intercept));
            s.table[x] = std::uint8_t(std::min(y, 255));
        }
    } else {
        int previous = first.x;
        for (int i = 0; i < 1024; ++i) {
            auto p = interpolate(s, double(i) / 1024);
            // Keep native branch order, including reversed endpoint inputs.
            if (p.x < previous)
                p.x = previous;
            else if (p.x < first.x)
                p.x = first.x;
            else if (p.x > last.x)
                p.x = last.x;
            s.table[p.x] = std::uint8_t(p.y);
            previous = p.x;
        }
    }
    for (int x = last.x; x < 256; ++x)
        s.table[x] = std::uint8_t(last.y);
    return s;
}
double remap_pressure(const PressureSetting& s, double raw, PressureInputSource source) {
    if (source == PressureInputSource::Mouse)
        return 1;
    if (source != PressureInputSource::Tablet || !std::isfinite(raw) || raw < 0 || raw > 1)
        throw std::invalid_argument("Tablet pressure must be finite and in0..1");
    const auto index = unsigned(-std::trunc(binary64(-255.0 * raw)));
    return binary64(double(s.table[index]) * 0x1.0101010101010p-8);
}
double stylos_drag_pressure(double mapped) {
    return mapped <= 0 ? 1.0 / 256 : mapped;
}
RasterStrokeSessionResult RasterStrokeSession::begin_raw_pressure(Point p, double raw, const PressureSetting& s,
                                                                  PressureInputSource source, std::stop_token stop) {
    return mapped([&](double pressure) { return begin(p, pressure, stop); }, s, raw, source);
}
RasterStrokeSessionResult RasterStrokeSession::append_raw_pressure(Point p, double raw, const PressureSetting& s,
                                                                   PressureInputSource source, std::stop_token stop) {
    return mapped([&](double pressure) { return append(p, pressure, stop); }, s, raw, source);
}
RasterStrokeSessionResult RasterStrokeSession::repeat_raw_pressure(Point p, double ms, double raw,
                                                                   const PressureSetting& s, PressureInputSource source,
                                                                   std::stop_token stop) {
    return mapped([&](double pressure) { return repeat(p, ms, pressure, stop); }, s, raw, source);
}
RasterStrokeSessionResult RasterStrokeSession::finish_raw_pressure(Point p, double raw, const PressureSetting& s,
                                                                   PressureInputSource source, std::stop_token stop) {
    return mapped([&](double pressure) { return finish(p, pressure, stop); }, s, raw, source);
}
}  // namespace retas
