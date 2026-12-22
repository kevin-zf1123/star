#include "retas/studio/render.hpp"
#include <cmath>
#include <complex>

namespace retas::studio {
ContinuousViewPoint ReferencePose::map(ContinuousViewPoint p) const {
    return {a * p.x - b * p.y + x, b * p.x + a * p.y + y};
}
ReferencePose ReferencePose::inverse() const {
    using Complex = std::complex<double>;
    if ((!a && !b) || !std::isfinite(a) || !std::isfinite(b) || !std::isfinite(x) || !std::isfinite(y))
        throw std::invalid_argument("Invalid reference transform");
    auto inverse = 1. / Complex(a, b);
    auto offset = -inverse * Complex(x, y);
    if (!std::isfinite(inverse.real()) || !std::isfinite(inverse.imag()) || !std::isfinite(offset.real()) ||
        !std::isfinite(offset.imag()))
        throw std::invalid_argument("Invalid reference transform");
    return {inverse.real(), inverse.imag(), offset.real(), offset.imag()};
}
Reference Reference::transformed(const Homography& delta) const {
    if (delta == Homography{})
        return *this;
    Reference next = *this;
    const auto& m = delta.m;
    if (m[6] == 0 && m[7] == 0 && m[8] > 0 && m[0] == m[4] && m[1] == -m[3]) {
        // A similarity keeps the existing numeric controls and residual map exact.
        const auto p = delta.map({pose.x, pose.y});
        next.pose = {(m[0] * pose.a - m[3] * pose.b) / m[8], (m[3] * pose.a + m[0] * pose.b) / m[8], p.x, p.y};
    } else {
        next.warp = pose.inverse().matrix() * delta * matrix();
    }
    (void)next.matrix().inverse();
    return next;
}
namespace {
using Complex = std::complex<double>;
std::array<ReferencePose, 2> split(Complex q, Complex shift, double t) {
    if (!(t >= 0 && t <= 1) || !std::isfinite(q.real()) || !std::isfinite(q.imag()) || !std::isfinite(shift.real()) ||
        !std::isfinite(shift.imag()) || q == Complex{})
        throw std::invalid_argument("Invalid reference transform");
    auto pose = [&](double exponent) {
        if (exponent == 0)
            return ReferencePose{};
        if (q == Complex{1., 0.})
            return ReferencePose{1, 0, shift.real() * exponent, shift.imag() * exponent};
        auto argument = std::arg(q) * exponent;
        auto scale_log = std::log(std::abs(q)) * exponent;
        // Form q^t - 1 without subtracting nearly equal real numbers.
        auto half = std::sin(argument * .5);
        Complex delta{std::expm1(scale_log) * std::cos(argument) - 2 * half * half,
                      std::exp(scale_log) * std::sin(argument)};
        Complex mul = exponent == 1 ? q : delta + 1.;
        Complex move = exponent == 1 ? shift : shift * delta / (q - 1.);
        ReferencePose result{mul.real(), mul.imag(), move.real(), move.imag()};
        (void)result.inverse();
        return result;
    };
    return {pose(t), pose(t - 1)};
}
}  // namespace
std::array<ReferencePose, 2> inbetween_poses(ReferencePose first, ReferencePose last, double fraction) {
    (void)first.inverse();
    (void)last.inverse();
    const Complex b{last.a, last.b};
    const auto relative = Complex{first.a, first.b} / b;
    const auto offset = Complex{first.x - last.x, first.y - last.y} / b;
    return split(relative, offset, fraction);
}
std::array<ReferencePose, 2> align_references(std::array<ContinuousViewPoint, 4> points, double t) {
    using Complex = std::complex<double>;
    auto read = [](ContinuousViewPoint pt) { return Complex{pt.x, pt.y}; };
    auto a = read(points[0]), b = read(points[1]), c = read(points[2]), d = read(points[3]);
    if (a == b || c == d || !(t >= 0 && t <= 1))
        throw std::invalid_argument("Choose two distinct points on each reference");
    // T maps the first landmark pair to the second. T^t on the first
    // and T^(t-1) on the second put both pairs at the same two positions.
    auto q = (d - c) / (b - a);
    auto shift = (c + d) * .5 - q * ((a + b) * .5);
    return split(q, shift, t);
}
}  // namespace retas::studio
