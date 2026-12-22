#include "plot.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace retas::brush::plot {
namespace {
constexpr int side = 1 << 10;
constexpr int Q = one;
constexpr double epsilon = 1e-8;
std::int64_t rounded(double x) {
    if (!(x >= -0x1p63 && x < 0x1p63))
        throw std::invalid_argument("Invalid brush transform");
    return std::int64_t(x + std::copysign(.50000001, x));
}
template <class Word> class RadialTable {
    using Row = std::array<Word, side>;
    std::array<std::unique_ptr<Row>, side> rows_;
    double hardness_{-1}, core_{}, plateau_{}, gain_{};
    int compute(unsigned x, unsigned y) const {
        const auto d2 = double(x * x + y * y) / (side * side);
        if (d2 >= 1)
            return 0;
        const auto curve = [](double t) { return t < .5 ? 1 - 2 * t * t : 2 * (1 - t) * (1 - t); };
        if constexpr (sizeof(Word) == 2) {
            if (d2 < plateau_)
                return Q;
            return int(Q * curve((std::sqrt(d2) - core_) / (1 - core_)));
        }
        return int(std::min(double(INT32_MAX), gain_ * curve(std::sqrt(d2))));
    }

public:
    void select(double h) {
        if (hardness_ == h)
            return;
        rows_ = {};
        hardness_ = h;
        core_ = 1.3 * h - .3;
        plateau_ = std::max(core_, 0.) * std::max(core_, 0.);
        gain_ = core_ <= 0 ? Q : Q / (1 - core_);
    }
    Row& scan(unsigned y) {
        // Materialize exactly the quadrant entries used by the current
        // pressure and angle. No diameter quantization during a taper.
        auto& row = rows_[y];
        constexpr auto empty = std::numeric_limits<Word>::max();
        if (!row) {
            row = std::make_unique_for_overwrite<Row>();
            row->fill(empty);
        }
        return *row;
    }
    int sample(Row& row, unsigned x, unsigned y) const {
        if (x >= side)
            return 0;
        auto& cell = row[x];
        if (cell == std::numeric_limits<Word>::max())
            cell = Word(compute(x, y));
        return cell;
    }
    int sample(unsigned x, unsigned y) {
        if (x >= side || y >= side)
            return 0;
        return sample(scan(y), x, y);
    }
};
template <class Word> RadialTable<Word>& table(double hardness) {
    // One current hardness per precision per rendering thread. A brush
    // change cannot keep an unbounded set of old tables or source images.
    thread_local RadialTable<Word> lut;
    lut.select(hardness);
    return lut;
}
// A circle maps a complete scanline to one radial lookup row. Combine
// antialiasing and the pressure-dependent feather in a single pass while
// retaining the two original fixed-point truncations.
template <class Word>
void circle_row(const Shape& s, int x0, int y, std::span<std::uint16_t> dst, int flow, double dy, double edge,
                double disk) {
    auto scale = rounded((side << 8) / s.radius);
    const double phase = s.aa ? .5 : 0.;
    auto magnitude = [](std::uint64_t v) {
        auto q = std::uint32_t(v >> 8);
        return q & 0x80000000u ? 0u - q : q;
    };
    auto oy = std::uint64_t(rounded((s.cy - phase) * scale));
    auto v = magnitude(std::uint64_t(scale) * y - oy);
    if (v >= side) {
        std::ranges::fill(dst, 0);
        return;
    }
    auto& lut = table<Word>(s.hardness);
    auto& row = lut.scan(v);
    auto pos = std::uint64_t(scale) * x0 - std::uint64_t(rounded((s.cx - phase) * scale));
    auto write = [&](int i, unsigned weight) {
        auto u = magnitude(pos);
        auto amount = std::uint64_t(weight) * lut.sample(row, u, v) >> 15;
        dst[i] = std::uint16_t(std::min<std::uint64_t>(Q, amount));
    };
    if (!s.aa) {
        auto extent = std::max(0., std::sqrt(disk) - .4);
        auto low = std::trunc(s.cx - extent), high = std::trunc(s.cx + extent);
        for (int i = 0; i < int(dst.size()); ++i, pos += scale) {
            auto x = x0 + i;
            if (x >= low && x <= high)
                write(i, flow);
            else
                dst[i] = 0;
        }
        return;
    }
    const auto inner = std::max(0., s.radius - edge);
    for (int i = 0; i < int(dst.size()); ++i, pos += scale) {
        auto dx = x0 + i - s.cx + .5;
        auto square = dx * dx + dy * dy;
        if (square >= s.radius * s.radius) {
            dst[i] = 0;
            continue;
        }
        auto weight = flow;
        if (square > inner * inner) {
            auto units = int(Q * std::min(1., (s.radius - std::sqrt(square)) / edge));
            weight = units * flow >> 15;
        }
        write(i, weight);
    }
}
template <class Word> void shade(const Shape& shape, int x, int y, std::span<std::uint16_t> weights) {
    auto& lut = table<Word>(shape.hardness);
    const auto scale = rounded((side << 8) / shape.radius);
    const double phase = shape.aa ? .5 : 0;
    const auto ox = rounded((shape.cx - phase) * scale), oy = rounded((shape.cy - phase) * scale);
    // The native lookup folds negative coordinates after the signed shift.
    // Use modular arithmetic for the fixed-width intermediate products.
    auto grid = [&](int t, std::int64_t center) {
        return std::uint32_t((std::uint64_t(scale) * t - std::uint64_t(center)) >> 8);
    };
    const auto Y = grid(y, oy);
    auto magnitude = [](std::uint32_t t) { return t & 0x80000000u ? 0u - t : t; };
    const bool circle = std::abs(shape.aspect - 1) <= epsilon;
    const auto [c, s] = shape.axes;
    const auto a = std::uint32_t(rounded(256 * c / shape.aspect)), b = std::uint32_t(rounded(256 * s / shape.aspect));
    const auto d = std::uint32_t(rounded(-256 * s)), e = std::uint32_t(rounded(256 * c));
    for (auto& weight : weights) {
        const auto X = grid(x++, ox);
        if (!weight)
            continue;
        const auto u = circle ? magnitude(X) : magnitude(X * a + Y * b) >> 8;
        const auto v = circle ? magnitude(Y) : magnitude(X * d + Y * e) >> 8;
        const auto ink = (std::uint64_t(weight) * lut.sample(u, v)) >> 15;
        weight = std::uint16_t(std::min<std::uint64_t>(Q, ink));
    }
}
struct Span {
    double left{}, right{}, discriminant{};
};
Span ellipse(Rotation axes, double cx, double t, double minor, double major) {
    auto [c, s] = axes;
    const double b = minor * minor, r = major * major;
    const auto a = b * s * s + r * c * c, z = (r - b) * s * c * t, k = b * c * c + r * s * s;
    const auto discriminant = z * z - a * (k * t * t - b * r);
    if (!(discriminant > 0))
        return {};
    const double half = std::sqrt(discriminant);
    return {cx - (z + half) / a, cx - (z - half) / a, discriminant};
}
template <class Put> void thin_row(const Shape& shape, double y, double w, int begin, int end, Put put) {
    const double b = shape.radius * shape.aspect;
    const double u = std::max(b * .5, b - .5), v = std::max(.8 * shape.radius, shape.radius - .8);
    const auto [c, s] = shape.axes;
    const auto feather = w > 0 ? std::max(0., std::min(w + 1.5, v - .75)) : 0.;
    // Intersect the row with both pairs of sides of the rotated rectangle.
    double left = begin - shape.cx - 1, right = end - shape.cx + 1;
    auto restrict_to = [&](double axis, double offset, double half) {
        if (std::abs(axis) <= epsilon)
            return std::abs(offset) <= half;
        const auto a = (-half - offset) / axis, z = (half - offset) / axis;
        left = std::max(left, std::min(a, z));
        right = std::min(right, std::max(a, z));
        return right > left;
    };
    if (!restrict_to(c, s * y, u) || !restrict_to(-s, c * y, v))
        return;
    left += shape.cx;
    right += shape.cx;
    for (int x = begin; x < end; ++x) {
        if (!shape.aa) {
            if (x >= std::trunc(left) && x <= std::trunc(right - 1))
                put(x, Q);
            continue;
        }
        if (x + 1 <= left || x >= right)
            continue;
        const auto d = std::abs(y * c - (x - shape.cx) * s);
        if (d >= v)
            continue;
        auto g = d > v - feather && feather > 0 ? (v - d) / feather : 1.;
        g *= std::min(1., x + 1 - left) * std::min(1., right - x);
        put(x, int(g * Q));
    }
}
template <class Put> void ellipse_row(const Shape& shape, double t, double w, int begin, int end, Put put) {
    const auto b = shape.radius * shape.aspect;
    if (b < w * .5 + 2) {
        thin_row(shape, t, w, begin, end, put);
        return;
    }
    auto outer = ellipse(shape.axes, shape.cx, t, b, shape.radius);
    if (!outer.discriminant)
        return;
    if (!shape.aa) {
        for (int x = begin; x < end; ++x)
            if (x >= std::trunc(outer.left) && x <= std::trunc(outer.right - 1.001))
                put(x, Q);
        return;
    }
    auto inner = ellipse(shape.axes, shape.cx, t, std::max(0., b - w), std::max(0., shape.radius - w));
    const double L = outer.left + .5, R = outer.right + .4999;
    if (!(L < R))
        return;
    auto l = inner.left + .5, r = inner.right + .4999;
    const auto quarter = std::lerp(L, R, .25), three = std::lerp(L, R, .75);
    double peak = 1;
    if (inner.discriminant > 1) {
        if (l > three) {
            r -= l - three;
            l = three;
        }
        if (r < quarter) {
            l += quarter - r;
            r = quarter;
        }
    } else {
        l = r = std::clamp(shape.cx + .5, quarter, three);
        auto [c, s] = shape.axes;
        peak = std::clamp((std::hypot(b * s, shape.radius * c) - std::abs(t)) / w, 0., 1.);
    }
    for (int x = begin; x < end; ++x) {
        if (x + 1 <= L || x + 1 >= R)
            continue;
        double k = peak;
        if (x < l)
            k *= (x + 1 - L) / (l - L + 1);
        else if (x >= r - 1)
            k *= (R - x - 1) / (R - r + 1);
        put(x, int(Q * std::clamp(k, 0., 1.)));
    }
}
}  // namespace
int hardness_sample(double hardness, bool raised, unsigned u, unsigned v) {
    if (u >= side || v >= side)
        return 0;
    if (hardness >= 1 - epsilon)
        return Q;
    return raised ? table<std::uint32_t>(hardness).sample(u, v) : table<std::uint16_t>(hardness).sample(u, v);
}
void Shape::row(int x0, int y, std::span<std::uint16_t> weights, int flow) const {
    if (aspect < epsilon) {
        std::ranges::fill(weights, 0);
        return;
    }
    const auto end = x0 + int(weights.size());
    const auto t = y - cy + .5;
    const double w = aa ? std::min(aa + .5, radius * aspect) : 0.;
    auto put = [&](int x, int q) { weights[std::size_t(x - x0)] = std::uint16_t((flow * q) >> 15); };
    if (std::abs(aspect - 1.) <= epsilon) {
        const auto disc = radius * radius - t * t;
        if (!(disc > 0)) {
            std::ranges::fill(weights, 0);
            return;
        }
        if (hardness < 1 - epsilon) {
            if (raised)
                circle_row<std::uint32_t>(*this, x0, y, weights, flow, t, w, disc);
            else
                circle_row<std::uint16_t>(*this, x0, y, weights, flow, t, w, disc);
            return;
        }
        if (!aa) {
            const double u = std::max(std::sqrt(disc) - .4, 0.);
            const auto l = std::trunc(cx - u), r = std::trunc(cx + u);
            auto first = int(std::clamp(l, double(x0), double(end)));
            auto last = int(std::clamp(r + 1., double(first), double(end)));
            std::fill_n(weights.begin(), first - x0, 0);
            std::fill_n(weights.begin() + (first - x0), last - first, std::uint16_t(flow));
            std::fill_n(weights.begin() + (last - x0), end - last, 0);
        } else {
            const auto inner = std::max(0., radius - w);
            for (int x = x0; x < end; ++x) {
                const auto d = x - cx + .5, d2 = d * d + t * t;
                if (d2 >= radius * radius) {
                    weights[x - x0] = 0;
                    continue;
                }
                put(x, d2 <= inner * inner ? Q : int(Q * std::min(1., (radius - std::sqrt(d2)) / w)));
            }
        }
    } else {
        std::ranges::fill(weights, 0);
        ellipse_row(*this, t, w, x0, end, put);
    }
    if (hardness < 1 - epsilon) {
        if (raised)
            shade<std::uint32_t>(*this, x0, y, weights);
        else
            shade<std::uint16_t>(*this, x0, y, weights);
    }
}
}  // namespace retas::brush::plot
