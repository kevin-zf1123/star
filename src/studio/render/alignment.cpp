#include "retas/studio/render.hpp"
#include "registration.hpp"
#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>

namespace retas::studio {
namespace {
bool similarity(const Homography& transform) {
    const auto& m = transform.m;
    if (m[6] != 0 || m[7] != 0 || !(m[8] > 0))
        return false;
    // Fused multiply-add can round opposite coefficients differently after
    // two rotations. Measure against the whole linear part, including near
    // quarter turns, never against a possibly very large translation.
    const auto norm = std::max({std::abs(m[0]), std::abs(m[1]), std::abs(m[3]), std::abs(m[4])});
    const auto tol = norm * (64 * std::numeric_limits<double>::epsilon());
    return norm > 0 && std::abs(m[0] - m[4]) <= tol && std::abs(m[1] + m[3]) <= tol;
}
}  // namespace
Reference registration_basis(Reference ref) {
    if (ref.warp != Homography{} && similarity(ref.warp)) {
        const auto m = ref.matrix().m;
        ref.pose = {m[0] / m[8], m[3] / m[8], m[2] / m[8], m[5] / m[8]};
        (void)ref.pose.inverse();
        ref.warp = {};
    }
    return ref;
}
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
    Reference next = registration_basis(*this);
    const auto& m = delta.m;
    if (similarity(delta)) {
        // A similarity keeps the existing numeric controls and residual map exact.
        const auto base = next.pose;
        const auto p = delta.map({base.x, base.y});
        next.pose = {(m[0] * base.a - m[3] * base.b) / m[8], (m[3] * base.a + m[0] * base.b) / m[8], p.x, p.y};
    } else {
        next.warp = next.pose.inverse().matrix() * delta * next.matrix();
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
    const auto unit = Complex{1., 0.};
    auto pose = [](Complex linear, Complex offset) {
        ReferencePose result{linear.real(), linear.imag(), offset.real(), offset.imag()};
        (void)result.inverse();
        return result;
    };
    if (t == 0)
        return {ReferencePose{}, pose(unit / q, -shift / q)};
    if (t == 1)
        return {pose(q, shift), ReferencePose{}};
    if (q == unit)
        return {pose(unit, t * shift), pose(unit, (t - 1.) * shift)};
    // T(z) = q*z + h.  T^t(z) = q^t*z + h*(q^t-1)/(q-1). Evaluating the
    // ratio directly at a very distant fixed point loses the translation.
    const auto w = q - unit;
    const auto left = std::polar(std::pow(std::abs(q), t), t * std::arg(q));
    Complex fraction;
    if (std::abs(w) < 1e-4) {
        const auto second = t * (t - 1.) / 2.;
        const auto third = second * (t - 2.) / 3.;
        fraction = t + w * (second + w * (third + w * (third * (t - 3.) / 4.)));
    } else {
        fraction = (left - unit) / w;
    }
    const auto move = shift * fraction;
    // Derive the second placement from the first so both use the same
    // rotation branch and the same translated result, also at a half turn.
    const auto right = left / q;
    return {pose(left, move), pose(right, move - right * shift)};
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
std::array<Reference, 2> register_inbetween(const Project& project, DrawingId owner, std::array<Reference, 2> refs,
                                            double fraction) {
    for (auto& row : refs)
        row = registration_basis(row);
    const auto& target = project.drawing(owner).document->data.base;
    const ContinuousViewPoint center{target.width() * .5, target.height() * .5};
    std::array<ReferencePose, 2> normalized;
    std::array<ContinuousViewPoint, 2> origins;
    for (unsigned i = 0; i < 2; ++i) {
        const auto& base = project.drawing(refs[i].id).document->data.base;
        origins[i] = refs[i].warp.map({base.width() * .5, base.height() * .5});
        const auto mid = refs[i].pose.map(origins[i]);
        auto& pose = normalized[i] = refs[i].pose;
        pose.x = (mid.x - center.x) / target.dpi;
        pose.y = (mid.y - center.y) / target.dpi;
        pose.a *= base.dpi / target.dpi;
        pose.b *= base.dpi / target.dpi;
    }
    const auto poses = inbetween_poses(normalized[0], normalized[1], fraction);
    for (unsigned i = 0; i < 2; ++i) {
        const auto& base = project.drawing(refs[i].id).document->data.base;
        auto& pose = refs[i].pose = poses[i];
        pose.a *= target.dpi / base.dpi;
        pose.b *= target.dpi / base.dpi;
        pose.x = center.x + pose.x * target.dpi - pose.a * origins[i].x + pose.b * origins[i].y;
        pose.y = center.y + pose.y * target.dpi - pose.b * origins[i].x - pose.a * origins[i].y;
        (void)pose.inverse();
    }
    return refs;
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
