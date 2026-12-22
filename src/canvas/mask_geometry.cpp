#include "retas/capacity.hpp"
#include "retas/mask_geometry.hpp"
#include "retas/filter_tool_settings.hpp"
#include "../vector/geometry/vector_temporary_coordinates.hpp"
#include "retas/numeric.hpp"
#include "retas/viewport.hpp"
#include "retas/raster_stroke_geometry.hpp"
#include <cmath>
#include <algorithm>
#include <stdexcept>

namespace retas {
namespace {
MaskPoint raw_stylos_point(ContinuousViewPoint p) {
    const auto raw = [](double v) {
        const double value = std::floor(numeric_detail::binary64(v * 16));
        if (!std::isfinite(value) || value < INT32_MIN || value > INT32_MAX)
            throw std::invalid_argument("Range brush point exceeds the raw coordinate domain");
        return int(value);
    };
    return {raw(p.x), raw(p.y)};
}
float range_pressure(double p) {
    if (!std::isfinite(p) || p < 0 || p > 1)
        throw std::invalid_argument("Invalid range brush pressure");
    return float(p);
}
float range_radius(const FilterToolRangeSettings& s, bool metric, double dpi, int zoom, StylosInputPlatform platform) {
    if (zoom <= 0 || !std::isfinite(dpi) || dpi <= 0)
        throw std::invalid_argument("Invalid range brush DPI or scale");
    const double physical = metric ? vector_temporary_detail::raw_millimeters(.5 * s.pen_width_mm, 16 * dpi, platform)
                                   : 8. * s.pen_width_px;
    if (!std::isfinite(physical) || physical <= 0 || physical > std::numeric_limits<float>::max())
        throw std::invalid_argument("Invalid range brush width");
    float raw = float(physical);
    if (s.sync_view_scale) {
        raw = platform == StylosInputPlatform::MacI386 ? raw * 4096.f / float(zoom) : float(double(raw) * 4096 / zoom);
    }
    return raw / 16.f;
}
}  // namespace
StylosRangeBrush::StylosRangeBrush(ContinuousViewPoint p, double pressure, float radius, bool variable,
                                   StylosInputPlatform platform)
    : down_(raw_stylos_point(p)), previous_(down_), pressure_(variable ? range_pressure(pressure) : 1.f),
      radius_(radius), variable_(variable), platform_(platform) {
    // circle_span receives a signed diameter. The scaled mask centers
    // use raw / 16, so adding a representable half-diameter also fits.
    if (!std::isfinite(radius) || radius <= 0 || 2.0 * radius > INT32_MAX)
        throw std::invalid_argument("Range brush diameter outside integer coordinates");
}
StylosRangeBrush::StylosRangeBrush(ContinuousViewPoint p, double pressure, const FilterToolRangeSettings& s,
                                   bool metric, double dpi, int zoom, StylosInputPlatform platform)
    : StylosRangeBrush(p, pressure, range_radius(s, metric, dpi, zoom, platform), s.pressure_on != 0, platform) {
}
Rect StylosRangeBrush::append(BinaryMask& mask, ContinuousViewPoint p, double pressure, bool release) {
    using numeric_detail::binary64;
    const auto raw = raw_stylos_point(p);
    if (!release && raw == previous_ && raw != down_)
        return {};
    const float next = release ? float(variable_) : variable_ ? range_pressure(pressure) : 1.f;
    const int x0 = previous_.x / 16, y0 = previous_.y / 16, x1 = raw.x / 16, y1 = raw.y / 16;
    const int dx = std::abs(x1 - x0), dy = std::abs(y1 - y0);
    const int major = std::max(dx, dy), minor = std::min(dx, dy);
    const auto charge = [&](std::uint64_t n) {
        constexpr std::uint64_t limit = retas::capacity::counter;
        if (n > limit - work_)
            throw std::length_error("Range brush work overflow");
        work_ += n;
    };
    charge(major + 1);
    int x = x0, y = y0, error = -major;
    const int sx = x1 > x0 ? 1 : -1, sy = y1 > y0 ? 1 : -1;
    const float step = major ? (next - pressure_) / float(major) : 0.f;
    float value = pressure_;
    int left = mask.width(), top = mask.height(), right = 0, bottom = 0;
    for (int n = 0; n <= major; ++n) {
        const double here = binary64(distance_ + std::hypot(double(x - x0), double(y - y0)));
        const double since = binary64(here - last_stamp_);
        const int elapsed = platform_ == StylosInputPlatform::MacI386 ? int(std::trunc(since + .5))
                                                                      : legacy_rt_double_to_int(since).value();
        const double r = binary64(double(radius_) * std::clamp(double(value), 0., 1.));
        if (!stamped_ || elapsed >= binary64(2 * r * 0.15)) {
            const int diameter = std::max(1, int(2 * float(r)));
            const int ox = x - diameter / 2, oy = y - diameter / 2;
            const int l = std::max(0, ox), t = std::max(0, oy), z = std::min(mask.width(), ox + diameter),
                      b = std::min(mask.height(), oy + diameter);
            if (l < z && t < b) {
                charge(std::uint64_t(z - l) * (b - t));
                for (int row = t; row < b; ++row) {
                    const auto span = raster_stroke_detail::circle_span(ox, diameter, row - oy);
                    for (int col = std::max(l, span[0]); col <= std::min(z - 1, span[1]); ++col)
                        mask.set(col, row);
                }
                left = std::min(left, l);
                top = std::min(top, t);
                right = std::max(right, z);
                bottom = std::max(bottom, b);
            }
            stamped_ = true;
            last_stamp_ = here;
        }
        if (n == major)
            break;
        if (dx >= dy)
            x += sx;
        else
            y += sy;
        error += 2 * minor;
        if (error >= 0) {
            error -= 2 * major;
            if (dx >= dy)
                y += sy;
            else
                x += sx;
        }
        value += step;
    }
    distance_ = binary64(distance_ + std::hypot(double(x1 - x0), double(y1 - y0)));
    previous_ = raw;
    pressure_ = next;
    return left < right && top < bottom ? Rect{left, top, right - left, bottom - top} : Rect{};
}
Rect mask_polygon(BinaryMask& mask, std::span<const MaskPoint> points, std::int64_t max_rows,
                  PolygonEdgeMode edge_mode) {
    // RCVOffscreen::FillPolygon, rcwCmn 0x10556210.
    // Each integer scanline includes both endpoints of the clipped span.
    struct Edge {
        int first, last;
        double x, step;
    };
    std::vector<Edge> edges;
    edges.reserve(points.size());
    int min_x = mask.width(), max_x = -1, min_y = mask.height(), max_y = -1;
    for (std::size_t i = 0; i < points.size(); ++i) {
        auto a = points[i], b = points[(i + 1) % points.size()];
        if (a.y == b.y)
            continue;
        if (a.y > b.y)
            std::swap(a, b);
        edges.push_back({a.y, b.y, double(a.x), (double(b.x) - a.x) / (double(b.y) - a.y)});
    }
    if (edges.empty())
        return {};  // Native all-horizontal polygons write nothing.
    std::sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) { return a.first < b.first; });
    const auto paint_span = [&](int y, int left, int right) {
        if (y < 0 || y >= mask.height())
            return;
        left = std::max(left, 0);
        right = std::min(right, mask.width() - 1);
        if (left > right)
            return;
        for (int x = left; x <= right; ++x)
            mask.set(x, y);
        min_x = std::min(min_x, left);
        max_x = std::max(max_x, right);
        min_y = std::min(min_y, y);
        max_y = std::max(max_y, y);
    };
    const int last =
        std::min(mask.height(), std::max_element(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) {
                                    return a.last < b.last;
                                })->last);
    // Off-image rows still participate in the exact binary64 recurrence.
    // Bound the raw iteration distance as well as the clipped pixel bbox.
    if (std::int64_t(last) - edges.front().first > max_rows)
        throw std::invalid_argument("作用范围过大，请分段操作或缩小范围。");
    std::vector<double> intersections;
    intersections.reserve(edges.size());
    for (std::int64_t y = edges.front().first; y < last; ++y) {
        intersections.clear();
        for (auto& edge : edges) {
            if (edge.first > y)
                break;
            if (y >= edge.last)
                continue;
            intersections.push_back(edge.x);
            // Preserve the per-row binary64 recurrence, including off-image
            // rows; multiplying the slope by the row index changes rounding.
            edge.x = retas::numeric_detail::binary64(edge.x + edge.step);
        }
        if (y < 0)
            continue;
        std::sort(intersections.begin(), intersections.end());
        if (intersections.size() % 2)
            throw std::invalid_argument("多边形的交点无效。");
        for (std::size_t i = 0; i < intersections.size(); i += 2) {
            const auto left = retas::legacy_rt_double_to_int(intersections[i]);
            const auto right = retas::legacy_rt_double_to_int(intersections[i + 1]);
            if (!left || !right)
                throw std::invalid_argument("多边形坐标超出支持范围。");
            if (edge_mode == PolygonEdgeMode::HalfOpen) {
                if (*right > 0)
                    paint_span(int(y), *left, *right - 1);
            } else
                paint_span(int(y), *left, *right);
        }
    }
    // flag=1 includes both span ends and replays horizontal edges. Sloping
    // edges have no independent outline pass; a bottom apex stays excluded.
    if (edge_mode == PolygonEdgeMode::Inclusive)
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto a = points[i], b = points[(i + 1) % points.size()];
            if (a.y == b.y)
                paint_span(a.y, std::min(a.x, b.x), std::max(a.x, b.x));
        }
    return max_x < min_x ? Rect{} : Rect{min_x, min_y, max_x - min_x + 1, max_y - min_y + 1};
}
}  // namespace retas
