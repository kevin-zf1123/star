#include "retas/viewport.hpp"
#include "retas/numeric.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace retas {
namespace {
int checked(std::int64_t value) {
    if (value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max())
        throw std::invalid_argument("Viewport coordinate is outside the supported integer range");
    return static_cast<int>(value);
}
int truncated(double value) {
    value = std::trunc(value);
    if (!std::isfinite(value) || value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max())
        throw std::invalid_argument("Viewport sample is outside the supported integer range");
    return static_cast<int>(value);
}
int rounded(double value) {
    const auto result = legacy_rt_double_to_int(value);
    if (!result)
        throw std::invalid_argument("Viewport mapping is outside the supported integer range");
    return *result;
}
int mul_div(int value, int multiplier, int divisor) {
    const auto result = legacy_rt_mul_div(value, multiplier, divisor);
    if (!result)
        throw std::invalid_argument("Viewport scale is outside the supported integer range");
    return *result;
}
using numeric_detail::binary64;
double scaled(double value, int zoom) {
    return binary64(binary64(value * zoom) / 4096.0);
}
int wrap(std::uint32_t bits) {
    return std::bit_cast<std::int32_t>(bits);
}
ViewPoint fixed_point(const FixedViewMatrix& m, ViewPoint p) {
    return {wrap(std::uint32_t(m.xx) * std::uint32_t(p.x) + std::uint32_t(m.xy) * std::uint32_t(p.y) +
                 std::uint32_t(m.tx)) >>
                12,
            wrap(std::uint32_t(m.yx) * std::uint32_t(p.x) + std::uint32_t(m.yy) * std::uint32_t(p.y) +
                 std::uint32_t(m.ty)) >>
                12};
}

}  // namespace
ViewPoint truncate_view_point(double x, double y) {
    return {truncated(x), truncated(y)};
}
ViewPoint NativePointMap::map(ViewPoint client) const {
    if (zoom_units <= 0)
        throw std::invalid_argument("Invalid viewport scale");
    const auto x = std::uint32_t(client.x) + std::uint32_t(scroll.x) - std::uint32_t(center.x);
    const auto y = std::uint32_t(client.y) + std::uint32_t(scroll.y) - std::uint32_t(center.y);
    const auto row = [&](int a, int b, int translation) {
        const auto bits = std::uint32_t(a) * x + std::uint32_t(b) * y + std::uint32_t(translation);
        const auto fixed = std::bit_cast<std::int32_t>(bits);
        return mul_div(fixed >> 12, 4096, zoom_units);
    };
    return {row(matrix.xx, matrix.xy, matrix.tx), row(matrix.yx, matrix.yy, matrix.ty)};
}
ContinuousViewPoint NativePointMap::map_continuous(ContinuousViewPoint client) const {
    if (zoom_units <= 0 || !std::isfinite(client.x) || !std::isfinite(client.y))
        throw std::invalid_argument("Invalid viewport sample or scale");
    const auto shift_x = std::bit_cast<std::int32_t>(std::uint32_t(scroll.x) - std::uint32_t(center.x));
    const auto shift_y = std::bit_cast<std::int32_t>(std::uint32_t(scroll.y) - std::uint32_t(center.y));
    const double x = binary64(client.x + shift_x), y = binary64(client.y + shift_y);
    const auto row = [&](int a, int b, int translation) {
        double result = binary64(b * y);
        result = binary64(binary64(a * x) + result);
        result = binary64(result + translation);
        result = binary64(result * 0.000244140625);
        result = binary64(result * 4096.0);
        result = binary64(result / zoom_units);
        if (!std::isfinite(result))
            throw std::invalid_argument("Viewport mapping is outside the supported range");
        return result;
    };
    return {row(matrix.xx, matrix.xy, matrix.tx), row(matrix.yx, matrix.yy, matrix.ty)};
}
ViewPoint NativePointMap::guide_point(ViewPoint client, ViewPoint origin) const {
    // sub_455BA0 subtracts owner-rect origin in floating point, not int32.
    const auto mapped = map_continuous({binary64(double(client.x) - origin.x), binary64(double(client.y) - origin.y)});
    return {rounded(mapped.x), rounded(mapped.y)};
}
NativeViewport::NativeViewport(ViewPoint page, ViewPoint viewport, int zoom_units, NativeViewOrientation orientation)
    : x_{page.x, viewport.x, 0, 0, 0, 0, page.x / 2}, y_{page.y, viewport.y, 0, 0, 0, 0, page.y / 2}, zoom_(zoom_units),
      orientation_(orientation) {
    rebuild();
    clamp_scroll();
    refresh_focus();
}
void NativeViewport::rebuild() {
    if (x_.page <= 0 || y_.page <= 0 || x_.viewport < 0 || y_.viewport < 0 || zoom_ <= 0)
        throw std::invalid_argument("Invalid viewport geometry");
    x_.scaled_page = mul_div(x_.page, zoom_, 4096);
    y_.scaled_page = mul_div(y_.page, zoom_, 4096);
    const auto radians = binary64(double(orientation_.degrees) * 0.017453292519943295);
    const int c = rounded(binary64(std::cos(radians) * 4096)), s = rounded(binary64(std::sin(radians) * 4096));
    const int a = orientation_.mirror_x ? -c : c, b = orientation_.mirror_y ? s : -s,
              cc = orientation_.mirror_x ? -s : s, d = orientation_.mirror_y ? -c : c;
    forward_ = {a, b, cc, d, 0, 0};
    int left = INT32_MAX, top = INT32_MAX, right = INT32_MIN, bottom = INT32_MIN;
    for (ViewPoint corner : {ViewPoint{}, ViewPoint{x_.scaled_page, 0}, ViewPoint{x_.scaled_page, y_.scaled_page},
                             ViewPoint{0, y_.scaled_page}}) {
        const auto p = fixed_point(forward_, corner);
        left = std::min(left, p.x);
        top = std::min(top, p.y);
        right = std::max(right, checked(std::int64_t(p.x) + 1));
        bottom = std::max(bottom, checked(std::int64_t(p.y) + 1));
    }
    const int width = checked(std::int64_t(right) - left), height = checked(std::int64_t(bottom) - top);
    forward_.tx = wrap(0u - (std::uint32_t(left) << 12));
    forward_.ty = wrap(0u - (std::uint32_t(top) << 12));
    inverse_ = {a,
                cc,
                b,
                d,
                wrap(std::uint32_t(a) * std::uint32_t(left) + std::uint32_t(cc) * std::uint32_t(top)),
                wrap(std::uint32_t(b) * std::uint32_t(left) + std::uint32_t(d) * std::uint32_t(top))};
    // 45E120 unions each corner as a one-pixel rectangle, including angle0.
    x_.center = orientation_.special_center ? rounded(binary64(.75 * x_.viewport))
                : x_.viewport > width       ? (x_.viewport - width) / 2
                                            : 0;
    y_.center = orientation_.special_center ? rounded(binary64(.75 * y_.viewport))
                : y_.viewport > height      ? (y_.viewport - height) / 2
                                            : 0;
    x_.max_scroll = std::max(0, checked(std::int64_t(orientation_.degrees ? width : x_.scaled_page) +
                                        2 * std::int64_t(x_.center) - x_.viewport));
    y_.max_scroll = std::max(0, checked(std::int64_t(orientation_.degrees ? height : y_.scaled_page) +
                                        2 * std::int64_t(y_.center) - y_.viewport));
    const auto projected = project_document({double(x_.focus), double(y_.focus)});
    const auto round_scroll = [](double v) { return truncated(binary64(v + (v < 0 ? -.5 : .5))); };
    x_.scroll = round_scroll(binary64(projected.x + x_.center - x_.viewport / 2));
    y_.scroll = round_scroll(binary64(projected.y + y_.center - y_.viewport / 2));
}
void NativeViewport::clamp_scroll() {
    x_.scroll = std::clamp(x_.scroll, 0, x_.max_scroll);
    y_.scroll = std::clamp(y_.scroll, 0, y_.max_scroll);
}
void NativeViewport::refresh_focus() {
    // 45DD50(1) and 460C10 call 45B390 after clamping. Empty rectangles do
    // not replace the saved focus.
    if (x_.viewport <= 0 || y_.viewport <= 0)
        return;
    const auto current = document_point({x_.viewport / 2, y_.viewport / 2});
    x_.focus = current.x;
    y_.focus = current.y;
}
void NativeViewport::resize(ViewPoint viewport) {
    auto next = *this;
    next.x_.viewport = viewport.x;
    next.y_.viewport = viewport.y;
    next.rebuild();
    next.clamp_scroll();
    next.refresh_focus();
    *this = next;
}
void NativeViewport::scroll_to(ViewPoint position) {
    auto next = *this;
    next.x_.scroll = std::clamp(position.x, 0, x_.max_scroll);
    next.y_.scroll = std::clamp(position.y, 0, y_.max_scroll);
    next.refresh_focus();
    *this = next;
}
void NativeViewport::scroll_by(ViewPoint delta) {
    scroll_to({checked(std::int64_t(x_.scroll) + delta.x), checked(std::int64_t(y_.scroll) + delta.y)});
}
void NativeViewport::drag_from(ViewPoint initial, ViewPoint start, ViewPoint current) {
    scroll_to({checked(std::int64_t(initial.x) + start.x - current.x),
               checked(std::int64_t(initial.y) + start.y - current.y)});
}
void NativeViewport::set_zoom(int zoom_units, std::optional<ViewPoint> anchor) {
    if (zoom_units <= 0)
        throw std::invalid_argument("Invalid viewport scale");
    const auto document_anchor = anchor ? std::optional(document_point(*anchor)) : std::nullopt;
    auto next = *this;
    if (zoom_units != zoom_) {
        next.zoom_ = zoom_units;
        next.rebuild();
    }
    if (document_anchor) {
        const auto projected = next.client_point(*document_anchor);
        if (zoom_units == zoom_ && projected == ViewPoint{x_.viewport / 2, y_.viewport / 2})
            return;
        next.x_.scroll = checked(std::int64_t(next.x_.scroll) + projected.x - next.x_.viewport / 2);
        next.y_.scroll = checked(std::int64_t(next.y_.scroll) + projected.y - next.y_.viewport / 2);
    }
    next.clamp_scroll();
    next.refresh_focus();
    *this = next;
}
ContinuousViewPoint NativeViewport::project_document(ContinuousViewPoint point) const {
    const auto x = scaled(point.x, zoom_), y = scaled(point.y, zoom_);
    const auto row = [&](int a, int b, int t) {
        return binary64(binary64(binary64(binary64(a * x) + binary64(b * y)) + t) / 4096.0);
    };
    return {row(forward_.xx, forward_.xy, forward_.tx), row(forward_.yx, forward_.yy, forward_.ty)};
}
void NativeViewport::set_orientation(NativeViewOrientation orientation) {
    auto next = *this;
    orientation.degrees %= 360;
    next.orientation_ = orientation;
    next.rebuild();
    next.clamp_scroll();
    next.refresh_focus();
    *this = next;
}
ViewPoint NativeViewport::document_point(ViewPoint client) const {
    const auto point = layer_move_mapper().map_continuous({double(client.x), double(client.y)});
    return {rounded(point.x), rounded(point.y)};
}
ViewPoint NativeViewport::client_point(ViewPoint document) const {
    const auto point = project_document({double(document.x), double(document.y)});
    return {rounded(binary64(point.x + x_.center - x_.scroll)), rounded(binary64(point.y + y_.center - y_.scroll))};
}
ViewPoint NativeViewport::snap_client_point(ViewPoint document) const {
    const auto point = fixed_point(forward_, {mul_div(document.x, zoom_, 4096), mul_div(document.y, zoom_, 4096)});
    return {wrap(std::uint32_t(point.x) - std::uint32_t(x_.scroll) + std::uint32_t(x_.center)),
            wrap(std::uint32_t(point.y) - std::uint32_t(y_.scroll) + std::uint32_t(y_.center))};
}
ViewPoint NativeViewport::layer_move_point(ViewPoint client) const {
    return layer_move_mapper().map(client);
}
}  // namespace retas
