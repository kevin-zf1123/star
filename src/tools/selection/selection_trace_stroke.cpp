#include "retas/capacity.hpp"
#include "retas/selection_trace_stroke.hpp"
#include "retas/raster_stroke_geometry.hpp"
#include "retas/numeric.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace retas {
namespace {
void require_integer_point(Point p) {
    for (double v : {p.x, p.y})
        if (!std::isfinite(v) || std::abs(v) > 10000000 || std::trunc(v) != v)
            throw std::invalid_argument("Trace requires bounded, already-quantized integer points");
}
float strength(bool enabled, double supplied) {
    if (!enabled)
        return 1;
    if (!std::isfinite(supplied) || supplied < 0 || supplied > 1)
        throw std::invalid_argument("Invalid trace pressure");
    return static_cast<float>(supplied);
}
float binary32(float value) {
    volatile float stored = value;
    return stored;
}
Rect unite(Rect a, Rect b) {
    if (a.width <= 0 || a.height <= 0)
        return b;
    if (b.width <= 0 || b.height <= 0)
        return a;
    const int x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, std::max(a.x + a.width, b.x + b.width) - x, std::max(a.y + a.height, b.y + b.height) - y};
}
}  // namespace
TraceStrokeSession::TraceStrokeSession(int width, int height, RasterStrokeRuntime runtime) : runtime_(runtime) {
    if (runtime.operation_mode != 2 || runtime.sampling_enabled || runtime.target_flags || runtime.mask_enabled ||
        runtime.hardness != 100 || runtime.interval != 15 || runtime.spacing_factor != 0.15 ||
        runtime.circle_antialias || runtime.subpixel_coordinates || runtime.pressure_on_opacity || runtime.fade_step ||
        runtime.stationary_repeat ||
        (runtime.pattern != RasterStrokePattern::Circle && runtime.pattern != RasterStrokePattern::Square))
        throw std::invalid_argument("Unsupported trace stroke runtime packet");
    if (!std::isfinite(runtime.radius_pixels) || runtime.radius_pixels <= 0 || runtime.radius_pixels > 10000000)
        throw std::invalid_argument("Invalid trace radius");
    // Allocation/iteration limits are rebuild safety policy, not native UI bounds.
    if (width <= 0 || height <= 0 || width > retas::capacity::extent || height > retas::capacity::extent ||
        std::uint64_t(width) * height > retas::capacity::pixels)
        throw std::invalid_argument("Trace carrier exceeds supported limits");
    mask_ = std::make_shared<BinaryMask>(width, height);
}
RasterStrokeSessionResult TraceStrokeSession::begin(Point point, double pressure, std::stop_token stop) {
    RasterStrokeSessionResult result;
    try {
        if (state_ != State::Idle)
            throw std::logic_error("Trace session has already begun");
        require_integer_point(point);
        const auto value = strength(runtime_.pressure_on, pressure);
        if (stop.stop_requested()) {
            result.cancelled = true;
            return result;
        }
        anchor_ = point;
        progress_.previous = point;
        progress_.previous_strength = value;
        progress_.input_samples = 1;
        state_ = State::Active;
    } catch (const std::exception& e) {
        result.handled = false;
        result.error = e.what();
    }
    return result;
}
RasterStrokeSessionResult TraceStrokeSession::advance(Point point, double pressure, bool finish, std::stop_token stop) {
    RasterStrokeSessionResult result;
    try {
        if (state_ != State::Active)
            throw std::logic_error("Trace session is not active");
        require_integer_point(point);
        const auto value = finish ? (runtime_.pressure_on ? 1.0f : 0.0f) : strength(runtime_.pressure_on, pressure);
        if (stop.stop_requested()) {
            result.cancelled = true;
            return result;
        }
        const auto from = progress_.previous;
        const bool at_anchor = point.x == anchor_.x && point.y == anchor_.y;
        // 542890 permits its origin point even when it equals the previous
        // endpoint. Other duplicate moves do not replace accepted pressure.
        if (!finish && !at_anchor && point.x == from.x && point.y == from.y)
            return result;
        const int dx = int(std::abs(point.x - from.x)), dy = int(std::abs(point.y - from.y));
        const bool x_major = dx >= dy;
        const int major = x_major ? dx : dy, minor = x_major ? dy : dx;
        if (major > retas::capacity::count)
            throw std::invalid_argument("Trace event exceeds walker budget");
        // SLTR 53F9D0 fixes renderer width-pressure flag +240 to one.
        // runtime_.pressure_on only gates event samples: PressureOff still
        // interpolates from one to the literal zero release sample.
        auto dab_runtime = runtime_;
        dab_runtime.pressure_on = true;
        auto candidate = progress_;
        std::shared_ptr<BinaryMask> staged;
        int x = int(from.x), y = int(from.y), error = -major;
        const int sx = point.x > from.x ? 1 : -1, sy = point.y > from.y ? 1 : -1;
        float sample = candidate.previous_strength;
        const float delta = major ? binary32(binary32(value - sample) / float(major)) : 0.0f;
        for (int step = 0; step <= major; ++step) {
            if (stop.stop_requested()) {
                result.cancelled = true;
                result.changed = false;
                result.dirty = {};
                result.dabs_emitted = 0;
                return result;
            }
            const double distance = numeric_detail::binary64(candidate.cumulative_distance +
                                                             std::hypot(double(x) - from.x, double(y) - from.y));
            const auto since =
                legacy_rt_double_to_int(numeric_detail::binary64(distance - candidate.last_dab_distance));
            if (!since)
                throw std::invalid_argument("Trace spacing distance overflow");
            const auto dab = raster_stroke_dab(dab_runtime, std::clamp(double(sample), 0.0, 1.0));
            if (!candidate.material_dabs || double(*since) >= dab.spacing_pixels) {
                const int diameter = std::max(1, int(2 * dab.radius_pixels));
                const int ox = x - diameter / 2, oy = y - diameter / 2;
                const int left = std::clamp(ox, 0, mask_->width()), top = std::clamp(oy, 0, mask_->height());
                const int right = std::clamp(ox + diameter, 0, mask_->width()),
                          bottom = std::clamp(oy + diameter, 0, mask_->height());
                if (right > left && bottom > top) {
                    if (!staged)
                        staged = std::make_shared<BinaryMask>(*mask_);
                    // 537040/537240 return the clipped diameter rectangle,
                    // not the selected-bit extent (important for circle corners).
                    result.dirty = unite(result.dirty, {left, top, right - left, bottom - top});
                    for (int row = top; row < bottom; ++row) {
                        if (stop.stop_requested()) {
                            result.cancelled = true;
                            result.changed = false;
                            result.dirty = {};
                            result.dabs_emitted = 0;
                            return result;
                        }
                        auto span = std::array<int, 2>{left, right - 1};
                        if (runtime_.pattern == RasterStrokePattern::Circle)
                            span = raster_stroke_detail::circle_span(ox, diameter, row - oy);
                        for (int col = std::max(left, span[0]); col < std::min(right, span[1] + 1); ++col) {
                            result.changed |= !staged->test(col, row);
                            staged->set(col, row);
                        }
                    }
                }
                ++result.dabs_emitted;
                ++candidate.dabs_emitted;
                ++candidate.material_dabs;
                candidate.last_dab_distance = distance;
            }
            if (step == major)
                break;
            if (x_major)
                x += sx;
            else
                y += sy;
            error += 2 * minor;
            if (error >= 0) {
                error -= 2 * major;
                if (x_major)
                    y += sy;
                else
                    x += sx;
            }
            sample = binary32(sample + delta);
        }
        candidate.cumulative_distance =
            numeric_detail::binary64(candidate.cumulative_distance + std::hypot(point.x - from.x, point.y - from.y));
        candidate.previous = point;
        candidate.previous_strength = value;
        ++candidate.input_samples;
        if (stop.stop_requested()) {
            result.cancelled = true;
            result.changed = false;
            result.dirty = {};
            result.dabs_emitted = 0;
            return result;
        }
        if (staged)
            mask_ = std::move(staged);
        progress_ = candidate;
        dirty_ = unite(dirty_, result.dirty);
        if (finish)
            state_ = State::Finished;
    } catch (const std::exception& e) {
        result.handled = false;
        result.changed = false;
        result.dirty = {};
        result.dabs_emitted = 0;
        result.error = e.what();
    }
    return result;
}
RasterStrokeSessionResult TraceStrokeSession::append(Point point, double pressure, std::stop_token stop) {
    return advance(point, pressure, false, stop);
}
RasterStrokeSessionResult TraceStrokeSession::finish(Point point, double pressure, std::stop_token stop) {
    return advance(point, pressure, true, stop);
}
void TraceStrokeSession::cancel() noexcept {
    mask_->clear();
    dirty_ = {};
    state_ = State::Cancelled;
}
Rect TraceStrokeSession::commit_bounds() const noexcept {
    if (state_ != State::Finished)
        return {};
    return {dirty_.x, dirty_.y, dirty_.width + 1, dirty_.height + 1};
}
}  // namespace retas
