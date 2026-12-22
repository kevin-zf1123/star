#include "retas/capacity.hpp"
#include "retas/vector_path_builder.hpp"
#include "retas/numeric.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace retas {
namespace {
constexpr double raw_limit = 1073741824.0;
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("Vector path build cancelled");
}
VectorPoint checked_point(double x, double y) {
    if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > raw_limit || std::abs(y) > raw_limit ||
        std::floor(x) != x || std::floor(y) != y)
        throw std::invalid_argument("Vector path exceeds the bounded integer raw domain");
    return {x, y};
}
VectorBounds united(VectorBounds a, VectorBounds b) {
    return {std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom)};
}
VectorBounds span_bounds(const VectorLineSpan& span) {
    const double margin = std::trunc(span.half_width) + 1;
    const auto left = std::min({span.start.x, span.control.x, span.end.x}) - margin;
    const auto top = std::min({span.start.y, span.control.y, span.end.y}) - margin;
    const auto right = std::max({span.start.x, span.control.x, span.end.x}) + margin + 1;
    const auto bottom = std::max({span.start.y, span.control.y, span.end.y}) + margin + 1;
    for (auto n : {left, top, right, bottom})
        if (std::abs(n) > raw_limit)
            throw std::invalid_argument("Vector path stroke bounds exceed the raw coordinate domain");
    return {int(left), int(top), int(right), int(bottom)};
}
VectorPoint floor_offset(VectorPoint center, double x, double y) {
    return checked_point(center.x + std::floor(x), center.y + std::floor(y));
}
double direction_angle(VectorPoint vector) {
    double value;
    if (vector.x > 0) {
        value = std::atan(vector.y / vector.x) * double(57.295776f);
        if (value < 0)
            value += 360;
    } else if (vector.x < 0)
        value = std::atan(vector.y / vector.x) * double(57.295776f) + 180;
    else
        value = vector.y >= 0 ? 90 : 270;
    return value;
}
float angle(VectorPoint vector) {
    return float(direction_angle(vector));
}
VectorPoint unit(VectorPoint a, VectorPoint b) {
    const auto x = b.x - a.x, y = b.y - a.y, length = std::sqrt(x * x + y * y);
    if (!std::isfinite(length) || length <= 0)
        throw std::invalid_argument("Collapsed Vector path corner direction");
    return {float(x / length), float(y / length)};
}
struct CornerHalf {
    std::uint32_t kind{};
    VectorPoint first, control0, middle, control1, last;
};
CornerHalf corner_half(VectorPoint center, float first, float second, float width) {
    using numeric_detail::binary64;
    // sub_5B5290, with fixed linear Model flags 15 (both join bits 4/8).
    float gap = float(double(second) - first);
    if (gap < 0)
        gap = float(double(gap) + 360);
    const auto direction = [](float degrees) {
        const auto radians = double(degrees) * double(0.017453292f);
        return VectorPoint{float(std::cos(radians)), float(std::sin(radians))};
    };
    const auto a = direction(float(double(first) + 180)), b = direction(float(double(second) + 180));
    const float ax = float(a.y * width), ay = float(-a.x * width), bx = float(-b.y * width), by = float(b.x * width);
    CornerHalf result;
    result.first = floor_offset(center, ax, ay);
    result.last = floor_offset(center, bx, by);
    if (gap < 185 || (std::abs(ax) < 1 && std::abs(ay) < 1) || (std::abs(bx) < 1 && std::abs(by) < 1))
        return result;
    if (gap < 210) {
        // 5B5290's CORNER_PARAM11, not a generic circular arc. The native
        // helper stores normalized X as F32 while keeping Y for the two
        // tangent tests; both control components are stored F32 before floor.
        result.kind = 2;
        const auto average = binary64(binary64(double(width) + width) * .5);
        const auto x = binary64(double(a.x) + b.x), y = binary64(double(a.y) + b.y);
        const auto inverse = binary64(1 / std::sqrt(binary64(binary64(x * x) + binary64(y * y))));
        const float ux = float(binary64(inverse * x));
        const auto uy = binary64(inverse * y);
        const float mx = float(binary64(double(ux) * average)), my = float(binary64(uy * average));
        const float d1 = float(binary64(binary64(double(ux) * a.y) - binary64(uy * a.x)));
        const float d2 = float(binary64(binary64(uy * b.x) - binary64(double(ux) * b.y)));
        const auto control = [&](float px, float py, float d) {
            double cx, cy;
            if (d == 0 || (average > binary64(double(d) * width) && average < binary64(double(width) / d))) {
                const auto numerator =
                    binary64(binary64(binary64(double(py) - my) * py) + binary64(binary64(double(px) - mx) * px));
                const auto denominator = binary64(binary64(double(mx) * py) - binary64(double(my) * px));
                const auto q = binary64(numerator / denominator);
                cx = binary64(double(mx) - binary64(double(my) * q));
                cy = binary64(binary64(q * mx) + my);
            } else {
                cx = binary64(binary64(double(mx) + px) * .5);
                cy = binary64(binary64(double(my) + py) * .5);
            }
            return floor_offset(center, float(cx), float(cy));
        };
        result.control0 = control(ax, ay, d1);
        result.middle = floor_offset(center, mx, my);
        result.control1 = control(bx, by, d2);
        return result;
    }
    if (gap >= 330) {
        result.kind = 4;
        const double x = double(a.x) + b.x, y = double(a.y) + b.y;
        const auto inverse = 1 / std::sqrt(x * x + y * y);
        const float nx = float(x * inverse), scale = float((double(width) + width) * 2);
        result.middle = floor_offset(center, float(double(nx) * scale), float(inverse * y * scale));
    } else {
        result.kind = 3;
        const auto determinant = binary64(binary64(double(bx) * ay) - binary64(double(by) * ax));
        if (determinant == 0)
            result.first = center;
        else {
            const auto t =
                binary64(binary64(binary64((double(ay) - by) * ay) + binary64((double(ax) - bx) * ax)) / determinant);
            const float x = float(binary64(double(bx) - binary64(double(by) * t))),
                        y = float(binary64(binary64(t * bx) + by));
            result.first = floor_offset(center, x, y);
        }
        result.last = result.first;
    }
    return result;
}
void insert_first(VectorEndpointProfile& profile, const CornerHalf& half) {
    profile.first_kind = half.kind;
    profile.point0 = half.first;
    if (half.kind == 2) {
        profile.control0 = half.control0;
        profile.middle = half.middle;
    } else if (half.kind == 4)
        profile.middle = half.middle;
}
void insert_second(VectorEndpointProfile& profile, const CornerHalf& half) {
    profile.second_kind = half.kind;
    profile.point2 = half.last;
    if (half.kind == 2) {
        profile.control1 = half.control1;
        profile.middle = half.middle;
    } else if (half.kind == 4)
        profile.middle = half.middle;
}
VectorPoint seam_corner(float degrees, VectorPoint center, VectorPoint weighted, bool first_side) {
    // sub_5B3F80: rotated weighted tangent, cot gate, floor before add.
    const auto cot = degrees < 89 ? 1 / std::tan(double(degrees) * double(0.017453292f)) : 0;
    const auto x = first_side ? weighted.y : -weighted.y, y = first_side ? -weighted.x : weighted.x;
    return floor_offset(center, cot * weighted.x + x, float(cot * weighted.y + y));
}
void seam_sample(VectorEndpointProfile& profile, const VectorLineSpan& span, float degrees, VectorPoint center,
                 VectorPoint weighted, float width, bool first_side, bool at_start) {
    using numeric_detail::binary64;
    // sub_5B40C0's fixed-linear branch. Its last payload argument is the
    // initial float32 projection parameter, retained in descriptor trim.
    const auto cot = degrees > 91 ? 1 / std::tan(double(degrees) * double(0.017453292f)) : 0;
    const auto qx = binary64(cot * weighted.x + center.x), qy = binary64(cot * weighted.y + center.y);
    const auto dx = span.end.x - span.start.x, dy = span.end.y - span.start.y;
    float t = float(std::abs(dx) <= std::abs(dy) ? (qy - span.start.y) / dy : (qx - span.start.x) / dx);
    if (!(t >= 0 && t <= 1))
        t = at_start ? 1.f : 0.f;
    const auto u = binary64(1 - double(t));
    const auto px = binary64(binary64(span.start.x * u) + binary64(span.end.x * t));
    const auto py = binary64(binary64(span.start.y * u) + binary64(span.end.y * t));
    const auto tangent = unit(span.start, span.end);
    const bool flip = first_side == at_start;
    const auto nx = flip ? -tangent.y : tangent.y, ny = flip ? tangent.x : -tangent.x;
    const auto value = checked_point(std::floor(binary64(nx * width + px)), std::floor(binary64(ny * width + py)));
    profile.middle = center;
    if (first_side) {
        profile.first_kind = 1;
        profile.point0 = value;
        profile.first_trim = t;
    } else {
        profile.second_kind = 1;
        profile.point2 = value;
        profile.second_trim = t;
    }
}
void profile_bounds(VectorLineSpan& span, const VectorSpanProfiles& profiles) {
    const auto include = [&](VectorPoint point) {
        checked_point(point.x, point.y);
        if (point.x + 1 > raw_limit || point.y + 1 > raw_limit)
            throw std::invalid_argument("Vector path corner profile bounds exceed the raw coordinate domain");
        span.bounds = united(span.bounds, {int(point.x), int(point.y), int(point.x) + 1, int(point.y) + 1});
    };
    const auto endpoint = [&](const VectorEndpointProfile& profile) {
        include(profile.point0);
        include(profile.point2);
        if (profile.first_kind == 2)
            include(profile.control0);
        if (profile.second_kind == 2)
            include(profile.control1);
        if (profile.first_kind == 1 || profile.first_kind == 2 || profile.first_kind == 4 || profile.second_kind == 1 ||
            profile.second_kind == 2 || profile.second_kind == 4)
            include(profile.middle);
    };
    if (profiles.start)
        endpoint(*profiles.start);
    if (profiles.end)
        endpoint(*profiles.end);
}
void linear_profiles(VectorLinearPathContour& contour, std::stop_token stop) {
    auto& spans = contour.geometry.strokes.front().spans;
    const auto n = spans.size();
    contour.profiles.resize(n);
    const float width = float(std::max(0.0, spans[0].half_width - .0625));
    // Each interior vertex has two incident edges with distinct Model owners.
    // sub_5B6E90 sorts their vertex->other endpoint headings, applies
    // sub_5B5290 cyclically and inserts current/previous halves in saved order.
    for (std::size_t i = 1; i < n; ++i) {
        poll(stop);
        const auto center = spans[i].start;
        float a = angle({spans[i - 1].start.x - center.x, spans[i - 1].start.y - center.y});
        float b = angle({spans[i].end.x - center.x, spans[i].end.y - center.y});
        const bool previous_first = a < b;
        if (!previous_first)
            std::swap(a, b);
        const auto first = corner_half(center, a, b, width), last = corner_half(center, b, a, width);
        if (!first.kind && !last.kind)
            continue;
        VectorEndpointProfile previous, next;
        if (previous_first) {
            insert_first(previous, first);
            insert_second(previous, last);
            insert_first(next, last);
            insert_second(next, first);
        } else {
            insert_first(next, first);
            insert_second(next, last);
            insert_first(previous, last);
            insert_second(previous, first);
        }
        contour.profiles[i - 1].end = previous;
        contour.profiles[i].start = next;
    }
    if (spans.front().start == spans.back().end) {
        // sub_5B4470 handles only the separate-identity, coordinate-equal outer
        // seam, after sub_5B7D70. It uses control->endpoint tangent headings.
        const auto center = spans.front().start;
        const auto first = unit(spans.front().control, center), last = unit(spans.back().control, center);
        const VectorPoint fw{float(first.x * width), float(first.y * width)},
            lw{float(last.x * width), float(last.y * width)};
        // sub_599B30 reads the original integer line, not the normalized tangent
        // previously stored by sub_595AC0 for the weighted offset vector. The
        // angle helper internally stores and reloads float32 on both calls
        // (ASM 671168..671178); the difference is then stored float32.
        const VectorPoint first_delta{center.x - spans.front().control.x, center.y - spans.front().control.y};
        const VectorPoint last_delta{center.x - spans.back().control.x, center.y - spans.back().control.y};
        float delta = float(double(angle(first_delta)) - angle(last_delta));
        if (delta >= 180)
            delta = float(double(delta) - 360);
        else if (delta <= -180)
            delta = float(double(delta) + 360);
        if (delta <= -30 || delta >= 30) {
            poll(stop);
            VectorEndpointProfile start, end;
            const float half = float(std::abs(double(delta) * .5)), other = float(180 - double(half));
            if (delta <= 0) {
                seam_sample(start, spans.front(), other, center, fw, width, true, true);
                start.second_kind = 3;
                start.point2 = seam_corner(half, center, fw, false);
                end.first_kind = 3;
                end.point0 = seam_corner(half, center, lw, true);
                seam_sample(end, spans.back(), other, center, lw, width, false, false);
            } else {
                start.first_kind = 3;
                start.point0 = seam_corner(half, center, fw, true);
                seam_sample(start, spans.front(), other, center, fw, width, false, true);
                seam_sample(end, spans.back(), other, center, lw, width, true, false);
                end.second_kind = 3;
                end.point2 = seam_corner(half, center, lw, false);
            }
            contour.profiles.front().start = start;
            contour.profiles.back().end = end;
            contour.geometry.archive.models.front().value.flags |= 0x10;
            contour.geometry.archive.models.back().value.flags |= 0x20;
        }
    }
    for (std::size_t i = 0; i < n; ++i) {
        poll(stop);
        profile_bounds(spans[i], contour.profiles[i]);
    }
}
}  // namespace
float vector_path_raw_half_width(double dpi, double width_mm, int width_px, bool metric) {
    using numeric_detail::binary64;
    if (!std::isfinite(dpi) || dpi <= 0)
        throw std::invalid_argument("Invalid Vector path owner resolution");
    double value;
    // sub_55DF30: store float32 raw half-width, with no rtDouble2Int.
    if (metric) {
        if (!std::isfinite(width_mm) || width_mm <= 0)
            throw std::invalid_argument("Invalid Vector path physical width");
        value = binary64(binary64(binary64(dpi * 16.0) * width_mm) * 0.01968503937007874);
    } else {
        if (width_px <= 0)
            throw std::invalid_argument("Invalid Vector path pixel width");
        value = double(std::int64_t(width_px) * 8);
    }
    const float width = float(value);
    if (!std::isfinite(width) || width <= 0 || width > 65536)
        throw std::invalid_argument("Vector path raw half-width exceeds the renderer's bounded domain");
    return width;
}
VectorLinearPathContour build_vector_linear_path_contour(std::span<const VectorPoint> input, float width,
                                                         std::uint64_t color, bool closed, std::stop_token stop) {
    poll(stop);
    if (input.size() < 2 || input.size() > retas::capacity::count || !std::isfinite(width) || width <= 0 ||
        width > 65536)
        throw std::invalid_argument("Vector path requires 2..100001 vertices and a positive bounded half-width");
    for (const auto point : input) {
        poll(stop);
        checked_point(point.x, point.y);
    }
    std::vector<VectorPoint> anchors(input.begin(), input.end());
    const auto count = input.size() - (closed ? 0 : 1);
    if (closed)
        anchors.push_back(anchors[0]);
    VectorLinearPathContour contour;
    auto& geometry = contour.geometry;
    auto& archive = geometry.archive;
    archive.high_water = {int(count), -1, int(count) - 1, int(count) - 1, -1, 0};
    VectorLineStroke stroke;
    stroke.color = color;
    stroke.spans.reserve(count);
    VectorLine line;
    line.half_width_bits = std::bit_cast<std::uint32_t>(width);
    line.color = color;
    for (std::size_t i = 0; i < count + 1; ++i) {
        if (!(i % 64))
            poll(stop);
        VectorVertex vertex;
        vertex.x = int(anchors[i].x);
        vertex.y = int(anchors[i].y);
        if (i)
            vertex.subcurves.push_back(int(i - 1));
        if (i < count)
            vertex.subcurves.push_back(int(i));
        archive.vertices.push_back({int(i), std::move(vertex), {}});
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (!(i % 64))
            poll(stop);
        if (anchors[i] == anchors[i + 1])
            throw std::invalid_argument("Collapsed integerized Vector path linear span");
        VectorLineSpan span;
        span.model_index = int(i);
        span.subcurve_index = int(i);
        span.start = anchors[i];
        span.end = anchors[i + 1];
        // sub_5A4F30 arithmetic-right-shift midpoint from the shared raw generator.
        const auto sx = span.start.x + span.end.x, sy = span.start.y + span.end.y;
        if (sx < std::numeric_limits<int>::min() || sx > std::numeric_limits<int>::max() ||
            sy < std::numeric_limits<int>::min() || sy > std::numeric_limits<int>::max())
            throw std::invalid_argument("Vector path linear midpoint exceeds the bounded integer sum domain");
        span.control = {std::floor(sx / 2), std::floor(sy / 2)};
        span.linear = true;
        span.fixed_width = true;
        span.half_width = width;
        span.round_start = i == 0;
        span.round_end = i + 1 == count;
        span.bounds = span_bounds(span);
        stroke.spans.push_back(span);
        VectorSubcurve subcurve;
        subcurve.vertex_a = int(i);
        subcurve.vertex_b = int(i + 1);
        subcurve.control_x = int(span.control.x);
        subcurve.control_y = int(span.control.y);
        subcurve.model = int(i);
        archive.subcurves.push_back({int(i), std::move(subcurve), {}});
        VectorModelCurve model;
        model.flags = 15;
        model.line = 0;
        model.subcurves = {int(i)};
        model.targets = {-1, -1};
        model.crosspoints = {-1, -1};
        archive.models.push_back({int(i), std::move(model), {}});
        line.members.push_back({int(i), 1});
    }
    geometry.strokes.push_back(std::move(stroke));
    linear_profiles(contour, stop);
    line.archived_bounds = geometry.strokes[0].spans[0].bounds;
    for (const auto& span : geometry.strokes[0].spans)
        line.archived_bounds = united(line.archived_bounds, span.bounds);
    archive.lines.push_back({0, std::move(line), {}});
    poll(stop);
    return contour;
}
}  // namespace retas
