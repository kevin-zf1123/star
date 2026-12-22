#include "retas/capacity.hpp"
#include "line_curve_square_mask.hpp"
#include "retas/mask_geometry.hpp"
#include "retas/numeric.hpp"
#include "../vector/geometry/vector_probe.hpp"
#include <algorithm>
#include <cmath>
namespace retas::line_curve_detail {
namespace {
using P = MaskPoint;
struct Budget {
    std::uint64_t work{};
    std::stop_token stop;
    void charge(std::uint64_t n) {
        if (stop.stop_requested())
            throw std::runtime_error("Square line cancelled");
        if (n > retas::capacity::counter - work)
            throw std::length_error("Square line work exceeds limits");
        work += n;
    }
};
P pixel(LineCurveRawPoint p) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || std::abs(p.x) > 1073741824. || std::abs(p.y) > 1073741824.)
        throw std::invalid_argument("Square line coordinate exceeds limits");
    return {int(p.x / 16), int(p.y / 16)};
}
void segment(BinaryMask& mask, P a, P b, int width, Budget& budget) {
    const int dx = b.x - a.x, dy = b.y - a.y;
    const auto ax = std::abs(dx), ay = std::abs(dy);
    budget.charge(std::uint64_t(ax + width) * std::uint64_t(ay + width));
    if (width == 1) {
        const int sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
        const bool x_major = ax >= ay;
        const int major = x_major ? ax : ay, minor = x_major ? ay : ax;
        int error = 2 * minor - major;
        for (int i = 0; i <= major; ++i) {
            if (!(i % 1024))
                budget.charge(0);
            mask.set(a.x, a.y);
            if (i == major)
                break;
            if (error >= 0) {
                if (x_major)
                    a.y += sy;
                else
                    a.x += sx;
                error -= 2 * major;
            }
            if (x_major)
                a.x += sx;
            else
                a.y += sy;
            error += 2 * minor;
        }
        return;
    }
    const auto corners = [&](P p) {
        return std::array<P, 4>{
            {p, {p.x + width - 1, p.y}, {p.x + width - 1, p.y + width - 1}, {p.x, p.y + width - 1}}};
    };
    const auto A = corners(a), B = corners(b);
    std::array<P, 6> vertices;
    if (dx >= 0 && dy >= 0)
        vertices = {A[0], A[1], B[1], B[2], B[3], A[3]};
    else if (dx < 0 && dy >= 0)
        vertices = {B[0], A[0], A[1], A[2], B[2], B[3]};
    else if (dx <= 0 && dy < 0)
        vertices = {B[0], B[1], A[1], A[2], A[3], B[3]};
    else
        vertices = {A[0], B[0], B[1], B[2], A[2], A[3]};
    mask_polygon(mask, vertices);
}
}  // namespace
Raster paint_square_mask(const Raster& source, const LineCurveRawDraft& draft, const VectorLineCurveMaterial& material,
                         const RasterSelection* selection, std::stop_token stop) {
    Budget budget{0, stop};
    budget.charge(0);
    if (source.depth != 32 && source.depth != 64)
        throw std::invalid_argument("Square line requires32/64-bit raster");
    if (selection && !selection->has_materialized_mask())
        throw std::invalid_argument("Square line selection has no backing");
    if (!std::isfinite(material.raw_half_width) || material.raw_half_width < 0 || material.raw_half_width > 65536)
        throw std::invalid_argument("Square line width exceeds limits");
    const int width = std::max(1, int(material.raw_half_width * .125));
    const auto a = pixel(draft.start), b = pixel(draft.end),
               c = draft.kind == VectorLineCurveKind::Quadratic ? pixel(draft.control) : a;
    int left = std::min(a.x, b.x), top = std::min(a.y, b.y), right = std::max(a.x, b.x), bottom = std::max(a.y, b.y);
    if (left == right)
        ++right;
    if (top == bottom)
        ++bottom;
    if (draft.kind == VectorLineCurveKind::Quadratic) {
        left = std::min(left, c.x);
        top = std::min(top, c.y);
        if (right <= c.x)
            right = c.x + 1;
        if (bottom <= c.y)
            bottom = c.y + 1;
    }
    right += width;
    bottom += width;
    --left;
    --top;
    ++right;
    ++bottom;
    left = std::max(0, left);
    top = std::max(0, top);
    right = std::min(source.width, right);
    bottom = std::min(source.height, bottom);
    if (selection) {
        const auto extent = selection->bounds();
        left = std::max(left, extent.x);
        top = std::max(top, extent.y);
        right = int(std::min<std::int64_t>(right, std::int64_t(extent.x) + extent.width));
        bottom = int(std::min<std::int64_t>(bottom, std::int64_t(extent.y) + extent.height));
    }
    Raster candidate = source;
    if (left >= right || top >= bottom)
        return candidate;
    const auto mask_bytes = ((std::uint64_t(source.width) + 31) / 32) * source.height * 4;
    const auto tile_count = std::uint64_t((right - 1) / 256 - left / 256 + 1) * ((bottom - 1) / 256 - top / 256 + 1);
    if (mask_bytes > retas::capacity::bytes ||
        (source.tiles.size() + tile_count) * source.tile_bytes() > retas::capacity::bytes - mask_bytes)
        throw std::length_error("Square line storage overflow");
    BinaryMask mask(source.width, source.height);
    if (draft.kind == VectorLineCurveKind::Line)
        segment(mask, a, b, width, budget);
    else if (draft.kind == VectorLineCurveKind::Quadratic) {
        vector_probe_detail::Budget query{budget.work, stop};
        const vector_probe_detail::Curve curve{{a.x, a.y}, {c.x, c.y}, {b.x, b.y}, false};
        const double length = vector_probe_detail::four_chord_length(curve, query);
        const auto count = std::max(2., std::trunc(numeric_detail::binary64(length * .25)));
        if (count > retas::capacity::count)
            throw std::length_error("Square curve sample limit");
        const float step = float(numeric_detail::binary64(1 / count));
        auto previous = a;
        for (int i = 1; i <= int(count); ++i) {
            const auto point =
                vector_probe_detail::integer_position(curve, float(numeric_detail::binary64(i * double(step))), query);
            const P next{point.x, point.y};
            segment(mask, previous, next, width, budget);
            previous = next;
        }
    } else
        throw std::invalid_argument("Invalid square line kind");
    const auto packed = material.runtime_color;
    Pixel ink{std::uint16_t(packed), std::uint16_t(packed >> 16), std::uint16_t(packed >> 32),
              std::uint16_t(packed >> 48)};
    if (source.depth == 32)
        ink = Pixel::rgba8(ink.r >> 8, ink.g >> 8, ink.b >> 8, ink.a >> 8);
    budget.charge(std::uint64_t(right - left) * (bottom - top));
    for (int y = top; y < bottom; ++y) {
        budget.charge(0);
        for (int x = left; x < right; ++x)
            if (mask.test(x, y) && (!selection || selection->native_mask_contains(x, y)) &&
                (ink.a || candidate.tiles.contains({x / 256, y / 256})))
                candidate.set_pixel(x, y, ink);
    }
    if (!ink.a)
        for (auto it = candidate.tiles.begin(); it != candidate.tiles.end();) {
            const auto coordinate = it->first;
            const int x = coordinate.x * 256, y = coordinate.y * 256;
            if (x >= right || x + 256 <= left || y >= bottom || y + 256 <= top) {
                ++it;
                continue;
            }
            bool empty = true;
            const auto stride = source.depth / 8;
            const auto& bytes = *it->second;
            for (int row = 0; row < std::min(256, source.height - y) && empty; ++row) {
                budget.charge(std::min(256, source.width - x));
                for (int column = 0; column < std::min(256, source.width - x); ++column) {
                    const auto offset = (std::size_t(row) * 256 + column) * stride;
                    if (bytes[offset + stride - 1] || (stride == 8 && bytes[offset + stride - 2])) {
                        empty = false;
                        break;
                    }
                }
            }
            if (empty)
                it = candidate.tiles.erase(it);
            else
                ++it;
        }
    budget.charge(0);
    return candidate;
}
}  // namespace retas::line_curve_detail
