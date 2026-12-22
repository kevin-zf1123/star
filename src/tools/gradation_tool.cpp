#include "retas/capacity.hpp"
#include "retas/gradation_tool.hpp"
#include "retas/numeric.hpp"
#include "vector/vector_gradation_tool.hpp"
#include "../vector/vector_shape_gradation.hpp"
#include "../document/modal_document_guard.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace retas {
namespace {
constexpr std::uint64_t max_bytes = retas::capacity::bytes, max_work = retas::capacity::counter;
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("GRAD operation cancelled");
}
void charge(std::uint64_t& total, std::uint64_t n, std::uint64_t limit, const char* message) {
    if (n > limit - total)
        throw std::length_error(message);
    total += n;
}
void material_gate(const GradationToolSettings& settings) {
    if (settings.type != 1 && settings.type != 2)
        throw std::invalid_argument("GRAD typed raster requires Type1 or Type2");
    if (settings.dither_choice < 0 || settings.dither_choice > 3)
        throw std::invalid_argument("GRAD typed raster requires DitherChoice0..3");
    if (settings.angle_lock)
        throw std::invalid_argument("GRAD AngleLock requires the external geometry adapter");
}
void provider_gate(const GradationToolSettings& settings, bool check_add = true) {
    if (settings.stops.empty() || settings.stops.size() > gradation_max_stops)
        throw std::invalid_argument("GRAD needs bounded nonempty finite ordered stops");
    if (check_add && settings.add != 0 && settings.add != 1)
        throw std::invalid_argument("GRAD typed raster requires Add0 or Add1");
    std::optional<float> previous;
    for (const auto& stop : settings.stops) {
        if (!std::isfinite(stop.position) || (previous && stop.position < *previous))
            throw std::invalid_argument("GRAD stops must be finite and nondecreasing");
        previous = stop.position;
    }
}
std::int32_t difference(std::int32_t a, std::int32_t b) {
    const auto d = std::int64_t(a) - b;
    if (d <= std::numeric_limits<std::int32_t>::min() || d > std::numeric_limits<std::int32_t>::max())
        throw std::invalid_argument("GRAD raw difference exceeds nonwrapping DWORD domain");
    return std::int32_t(d);
}
// Runtime rcwCmn cbDitherTable256 literal, ASM263698..263714, in byte order.
constexpr std::array<std::uint8_t, 256> dither{
    {0x00, 0x80, 0x20, 0xa0, 0x08, 0x88, 0x28, 0xa8, 0x02, 0x82, 0x22, 0xa2, 0x0a, 0x8a, 0x2a, 0xaa, 0xc0, 0x40, 0xe0,
     0x60, 0xc8, 0x48, 0xe8, 0x68, 0xc2, 0x42, 0xe2, 0x62, 0xca, 0x4a, 0xea, 0x6a, 0x30, 0xb0, 0x10, 0x90, 0x38, 0xb8,
     0x18, 0x98, 0x32, 0xb2, 0x12, 0x92, 0x3a, 0xba, 0x1a, 0x9a, 0xf0, 0x70, 0xd0, 0x50, 0xf8, 0x78, 0xd8, 0x58, 0xf2,
     0x72, 0xd2, 0x52, 0xfa, 0x7a, 0xda, 0x5a, 0x0c, 0x8c, 0x2c, 0xac, 0x04, 0x84, 0x24, 0xa4, 0x0e, 0x8e, 0x2e, 0xae,
     0x06, 0x86, 0x26, 0xa6, 0xcc, 0x4c, 0xec, 0x6c, 0xc4, 0x44, 0xe4, 0x64, 0xce, 0x4e, 0xee, 0x6e, 0xc6, 0x46, 0xe6,
     0x66, 0x3c, 0xbc, 0x1c, 0x9c, 0x34, 0xb4, 0x14, 0x94, 0x3e, 0xbe, 0x1e, 0x9e, 0x36, 0xb6, 0x16, 0x96, 0xfc, 0x7c,
     0xdc, 0x5c, 0xf4, 0x74, 0xd4, 0x54, 0xfe, 0x7e, 0xde, 0x5e, 0xf6, 0x76, 0xd6, 0x56, 0x03, 0x83, 0x23, 0xa3, 0x0b,
     0x8b, 0x2b, 0xab, 0x01, 0x81, 0x21, 0xa1, 0x09, 0x89, 0x29, 0xa9, 0xc3, 0x43, 0xe3, 0x63, 0xcb, 0x4b, 0xeb, 0x6b,
     0xc1, 0x41, 0xe1, 0x61, 0xc9, 0x49, 0xe9, 0x69, 0x33, 0xb3, 0x13, 0x93, 0x3b, 0xbb, 0x1b, 0x9b, 0x31, 0xb1, 0x11,
     0x91, 0x39, 0xb9, 0x19, 0x99, 0xf3, 0x73, 0xd3, 0x53, 0xfb, 0x7b, 0xdb, 0x5b, 0xf1, 0x71, 0xd1, 0x51, 0xf9, 0x79,
     0xd9, 0x59, 0x0f, 0x8f, 0x2f, 0xaf, 0x07, 0x87, 0x27, 0xa7, 0x0d, 0x8d, 0x2d, 0xad, 0x05, 0x85, 0x25, 0xa5, 0xcf,
     0x4f, 0xef, 0x6f, 0xc7, 0x47, 0xe7, 0x67, 0xcd, 0x4d, 0xed, 0x6d, 0xc5, 0x45, 0xe5, 0x65, 0x3f, 0xbf, 0x1f, 0x9f,
     0x37, 0xb7, 0x17, 0x97, 0x3d, 0xbd, 0x1d, 0x9d, 0x35, 0xb5, 0x15, 0x95, 0xff, 0x7f, 0xdf, 0x5f, 0xf7, 0x77, 0xd7,
     0x57, 0xfd, 0x7d, 0xdd, 0x5d, 0xf5, 0x75, 0xd5, 0x55}};
struct Sampler {
    GradationAxisPacket axis;
    std::int32_t dx{}, dy{};
    std::int64_t squared{};
    double u{}, v{}, cosine{}, negative_sine{};
    explicit Sampler(GradationAxisPacket packet, std::uint32_t type) : axis(packet) {
        const auto r = numeric_detail::binary64;
        dx = difference(packet.end_x, packet.start_x);
        dy = difference(packet.end_y, packet.start_y);
        squared = std::int64_t(dx) * dx + std::int64_t(dy) * dy;
        if (type == 2) {
            if (!std::isfinite(packet.minor_ratio) || packet.minor_ratio <= 0 || !squared)
                throw std::invalid_argument("GRAD Type2 requires finite positive ratio and nonzero axis");
            const double length = r(std::sqrt(r(r(double(dx) * dx) + r(double(dy) * dy))));
            u = r(1.0 / length);
            v = r(1.0 / r(double(packet.minor_ratio) * length));
            double angle;
            constexpr double degrees = double(std::bit_cast<float>(std::uint32_t(0x42652ee0)));
            if (dx > 0) {
                angle = r(std::atan2(r(double(dy) / dx), 1.0) * degrees);
                if (angle < 0)
                    angle = r(angle + 360.0);
            } else if (dx < 0)
                angle = r(r(std::atan2(r(double(dy) / dx), 1.0) * degrees) + 180.0);
            else
                angle = dy < 0 ? 270.0 : 90.0;
            const double theta = r(double(float(angle)) * std::bit_cast<double>(std::uint64_t(0x3f91df46a2529d39)));
            cosine = r(std::cos(theta));
            negative_sine = r(-std::sin(theta));
            if (!std::isfinite(u) || !std::isfinite(v))
                throw std::invalid_argument("GRAD Type2 inverse radius exceeds numeric domain");
        }
    }
    float parameter(std::int32_t x, std::int32_t y, const GradationToolSettings& settings) const {
        const auto r = numeric_detail::binary64;
        const auto qx = difference(x, axis.start_x), qy = difference(y, axis.start_y);
        float t = 0;
        if (settings.type == 1) {
            if (squared >= std::numeric_limits<std::int32_t>::max()) {
                const double numerator = r(r(double(qy) * dy) + r(double(qx) * dx));
                const double denominator = r(r(double(dy) * dy) + r(double(dx) * dx));
                t = float(r(numerator / denominator));
            } else if (squared) {
                const auto dot = std::int64_t(dx) * qx + std::int64_t(dy) * qy;
                const auto numerator = std::clamp<std::int64_t>(dot, -2147483647, 2147483647);
                t = float(r(double(numerator) / double(squared)));
            }
        } else {
            const float xx = float(r(r(r(cosine * qx) - r(negative_sine * qy)) * u));
            const double yy = r(r(r(cosine * qy) + r(negative_sine * qx)) * v);
            t = float(r(std::sqrt(r(r(double(xx) * xx) + r(yy * yy)))));
        }
        if (settings.dither_choice) {
            constexpr std::array<std::uint32_t, 4> coefficients{0, 0x37a7c5ac, 0x38a7c5ac, 0x399d4952};
            // Signed arithmetic shift then low4bits, matching native pixel phase.
            const auto px = std::uint32_t(x >> 4) & 15u, py = std::uint32_t(y >> 4) & 15u;
            const int value = int(dither[py * 16 + px]) - 127;
            const double coefficient = std::bit_cast<float>(coefficients[std::size_t(settings.dither_choice)]);
            t = float(r(r(double(value) * coefficient) + double(t)));
        }
        if (!std::isfinite(t))
            throw std::invalid_argument("GRAD sample exceeds finite F32 parameter domain");
        return t;
    }
};
Pixel packed(std::uint64_t color) {
    return {std::uint16_t(color), std::uint16_t(color >> 16), std::uint16_t(color >> 32), std::uint16_t(color >> 48)};
}
Pixel narrow(Pixel p, int depth) {
    return depth == 32 ? Pixel::rgba8(p.r >> 8, p.g >> 8, p.b >> 8, p.a >> 8) : p;
}
Pixel sample(const GradationToolSettings& settings, const Sampler& sampler, std::int32_t x, std::int32_t y, int depth) {
    const float t = sampler.parameter(x, y, settings);
    const auto& stops = settings.stops;
    if (t <= stops.front().position)
        return narrow(packed(stops.front().color), depth);
    if (t >= stops.back().position)
        return narrow(packed(stops.back().color), depth);
    const auto upper = std::lower_bound(stops.begin() + 1, stops.end(), t,
                                        [](const GradationStop& node, float value) { return node.position < value; });
    const auto& lower = *(upper - 1);
    const auto r = numeric_detail::binary64;
    const auto weight = std::uint64_t(
        std::trunc(r(r(r(double(upper->position) - t) / r(double(upper->position) - lower.position)) * 65536.0)));
    const auto a = packed(lower.color), b = packed(upper->color);
    const auto lane = [&](unsigned lo, unsigned hi) {
        return std::uint16_t((std::uint64_t(lo) * weight + std::uint64_t(hi) * (65536 - weight)) >> 16);
    };
    return narrow({lane(a.r, b.r), lane(a.g, b.g), lane(a.b, b.b), lane(a.a, b.a)}, depth);
}
bool same_length(const Length& a, const Length& b) noexcept {
    // Inactive retained metadata can contain arbitrary IEEE bits. Stale
    // admission observes raw state, including NaN payloads and signed zero.
    return a.unit == b.unit && std::bit_cast<std::uint64_t>(a.value) == std::bit_cast<std::uint64_t>(b.value) &&
           std::bit_cast<std::uint64_t>(a.reference) == std::bit_cast<std::uint64_t>(b.reference);
}
template <std::size_t N> bool same_lengths(const std::array<Length, N>& a, const std::array<Length, N>& b) noexcept {
    for (std::size_t i = 0; i < N; ++i)
        if (!same_length(a[i], b[i]))
            return false;
    return true;
}
bool same_common(const CommonElement& a, const CommonElement& b) noexcept {
    return a.width == b.width && a.height == b.height && a.depth == b.depth && a.resolution == b.resolution &&
           a.flags == b.flags && a.x == b.x && a.y == b.y && same_lengths(a.position, b.position) &&
           a.opacity == b.opacity && a.opacity_mode == b.opacity_mode;
}
Rect clipped(Rect b, const Raster& r) {
    if (b.width < 0 || b.height < 0)
        throw std::invalid_argument("GRAD selection has negative bounds");
    const auto l = std::clamp<std::int64_t>(b.x, 0, r.width), t = std::clamp<std::int64_t>(b.y, 0, r.height);
    const auto right = std::clamp<std::int64_t>(std::int64_t(b.x) + b.width, l, r.width),
               bottom = std::clamp<std::int64_t>(std::int64_t(b.y) + b.height, t, r.height);
    return {int(l), int(t), int(right - l), int(bottom - t)};
}
Rect damage(Rect b, const CommonElement& owner) {
    const auto x = std::int64_t(b.x) + owner.x, y = std::int64_t(b.y) + owner.y;
    if (x < std::numeric_limits<int>::min() || y < std::numeric_limits<int>::min() ||
        x + b.width > std::numeric_limits<int>::max() || y + b.height > std::numeric_limits<int>::max())
        throw std::invalid_argument("GRAD document damage exceeds integer domain");
    return {int(x), int(y), b.width, b.height};
}
GradationToolResult interruption(std::stop_token stop, const std::exception& error) {
    GradationToolResult result;
    if (stop.stop_requested()) {
        result.handled = true;
        result.cancelled = true;
    } else
        result.error = error.what();
    return result;
}
}  // namespace

bool can_apply_gradation(const DocumentData& data) noexcept {
    if (vector_gradation_detail::target(data))
        return true;
    if (data.current_layer < 0 || std::size_t(data.current_layer) >= data.layers.size())
        return false;
    const auto& owner = data.layers[std::size_t(data.current_layer)];
    const auto* target = data.active_plane();
    if (owner.opaque || owner.family != 0x10000100 || owner.common.flags[0] || !owner.common.flags[1] ||
        !owner.common.flags[2] || !target || target->opaque || target->family != 0x10000001 ||
        target->common.flags[0] || !target->common.flags[1] || !target->common.flags[2] ||
        target->common.opacity_mode != 1 || !target->raster)
        return false;
    const auto& r = *target->raster;
    const auto dpi = data.base.dpi;
    if (!r.can_edit() || r.width <= 0 || r.height <= 0 || r.width > retas::capacity::extent ||
        r.height > retas::capacity::extent || std::uint64_t(r.width) * r.height > retas::capacity::pixels ||
        target->common.width != r.width || target->common.height != r.height || target->common.depth != r.depth ||
        !std::isfinite(dpi) || dpi <= 0 || owner.common.resolution != dpi || target->common.resolution != dpi ||
        r.resolution != dpi)
        return false;
    std::uint64_t bytes{};
    for (const auto& [coord, tile] : r.tiles) {
        if (coord.x < 0 || coord.y < 0 || std::int64_t(coord.x) * 256 >= r.width ||
            std::int64_t(coord.y) * 256 >= r.height || !tile || tile->size() != r.tile_bytes() ||
            tile->size() > max_bytes - bytes)
            return false;
        bytes += tile->size();
    }
    return true;
}
Pixel gradation_tool_pixel(const GradationToolSettings& settings, GradationAxisPacket axis, std::int32_t x,
                           std::int32_t y, int depth) {
    material_gate(settings);
    provider_gate(settings);
    if (depth != 32 && depth != 64)
        throw std::invalid_argument("GRAD requires output32 or64");
    return sample(settings, Sampler(axis, settings.type), x, y, depth);
}
Pixel gradation_add_pixel(Pixel destination, Pixel gradient, int depth) {
    if (depth != 32 && depth != 64)
        throw std::invalid_argument("GRAD Add requires output32 or64");
    if (depth == 32)
        for (const auto p : {destination, gradient})
            for (auto lane : {p.r, p.g, p.b, p.a})
                if (lane % 257)
                    throw std::invalid_argument("GRAD Add32 requires canonical byte-expanded lanes");
    const unsigned m = depth == 32 ? 255 : 65535;
    const unsigned divisor = depth == 32 ? 257 : 1;
    const unsigned s = gradient.a / divisor, a = destination.a / divisor;
    if (s == m || !a)
        return gradient;
    if (!s && a == m)
        return destination;
    const unsigned k = unsigned(std::uint64_t(m - s) * a / m), alpha = m - unsigned(std::uint64_t(m - s) * (m - a) / m);
    const auto r = numeric_detail::binary64;
    const double inverse = alpha && alpha < m ? r(1.0 / double(alpha)) : 0;
    const auto lane = [&](unsigned d, unsigned g) {
        const unsigned premultiplied = m - unsigned(std::uint64_t(s) * (m - g / divisor) / m);
        const unsigned subtraction = unsigned(std::uint64_t(k) * (m - d / divisor) / m);
        const unsigned p = premultiplied > subtraction ? premultiplied - subtraction : 0;
        const double value = alpha && alpha < m
                                 ? std::max(0.0, r(double(m) - r(double(std::uint64_t(m) * (m - p)) * inverse)))
                                 : double(p);
        return std::uint16_t(std::uint64_t(std::trunc(value)) * divisor);
    };
    return {lane(destination.r, gradient.r), lane(destination.g, gradient.g), lane(destination.b, gradient.b),
            std::uint16_t(alpha * divisor)};
}
GradationToolResult apply_gradation(DocumentData& data, const GradationToolSettings& settings, GradationAxisPacket axis,
                                    const std::optional<RasterSelection>& selection, std::stop_token stop) {
    try {
        poll(stop);
        if (vector_gradation_detail::target(data)) {
            if (selection)
                throw std::invalid_argument("GRAD vector needs an actual frozen vector selection");
            return vector_gradation_detail::apply(data, settings, axis, {}, nullptr, stop);
        }
        if (!can_apply_gradation(data))
            throw std::invalid_argument("GRAD requires marked visible nonbusy normal same-DPI32/64 raster");
        material_gate(settings);
        provider_gate(settings);
        const Sampler sampler(axis, settings.type);
        const auto& source = *data.active_plane()->raster;
        if (selection && !selection->has_materialized_mask())
            throw std::invalid_argument("GRAD selection needs its materialized carrier");
        const Rect rectangle =
            selection ? clipped(selection->bounds(), source) : Rect{0, 0, source.width, source.height};
        GradationToolResult result;
        result.handled = result.accepted = true;
        if (rectangle.width <= 0 || rectangle.height <= 0)
            return result;
        // All query subtractions are admitted before constructing a COW raster.
        for (int x : {rectangle.x, rectangle.x + rectangle.width - 1})
            for (int y : {rectangle.y, rectangle.y + rectangle.height - 1}) {
                (void)difference(x * 16, axis.start_x);
                (void)difference(y * 16, axis.start_y);
                (void)sampler.parameter(x * 16, y * 16, settings);
            }
        std::uint64_t work{};
        const auto pixels = std::uint64_t(rectangle.width) * rectangle.height;
        charge(work, pixels * (3 + std::bit_width(settings.stops.size())), max_work, "GRAD work overflow");
        const std::uint64_t columns = std::uint64_t((rectangle.x + rectangle.width - 1) / 256 - rectangle.x / 256 + 1);
        const std::uint64_t rows = std::uint64_t((rectangle.y + rectangle.height - 1) / 256 - rectangle.y / 256 + 1);
        const auto rectangle_bytes = columns * rows * source.tile_bytes();
        if (rectangle_bytes > max_bytes)
            throw std::length_error("GRAD scratch size overflow");
        std::uint64_t candidate_bytes{};
        for (const auto& [coordinate, tile] : source.tiles) {
            (void)coordinate;
            poll(stop);
            charge(candidate_bytes, tile->size(), max_bytes, "GRAD source storage overflow");
        }
        charge(candidate_bytes, rectangle_bytes, max_bytes, "GRAD retained-plus-COW storage overflow");
        poll(stop);
        Raster candidate = source;
        // GetBlockArea/current-block write admission materializes the whole
        // physical rectangle before a masked generation pass. Keep blank
        // transparent-white blocks; GRAD itself has no proven alpha Optimize.
        for (int ty = rectangle.y / 256; ty <= (rectangle.y + rectangle.height - 1) / 256; ++ty)
            for (int tx = rectangle.x / 256; tx <= (rectangle.x + rectangle.width - 1) / 256; ++tx) {
                poll(stop);
                const int x = std::max(rectangle.x, tx * 256), y = std::max(rectangle.y, ty * 256);
                candidate.set_pixel(x, y, source.pixel(x, y));
            }

        for (int y = rectangle.y; y < rectangle.y + rectangle.height; ++y) {
            poll(stop);
            for (int x = rectangle.x; x < rectangle.x + rectangle.width; ++x) {
                if (!(x % 256))
                    poll(stop);
                const bool covered = !selection || selection->contains(x, y);
                if (!settings.add && !covered)
                    continue;
                const Pixel gradient = covered ? sample(settings, sampler, x * 16, y * 16, source.depth) : Pixel{};
                const auto before = source.pixel(x, y);
                const auto after = settings.add ? gradation_add_pixel(before, gradient, source.depth) : gradient;
                if (before != after)
                    ++result.changed_pixels;
                candidate.set_pixel(x, y, after);
            }
        }
        poll(stop);
        static_assert(std::is_nothrow_move_assignable_v<Raster>);
        *data.active_plane()->raster = std::move(candidate);
        data.active_plane()->pixels_changed = true;
        result.performed = result.storage_changed = true;
        result.dirty = rectangle;
        return result;
    } catch (const std::exception& error) {
        return interruption(stop, error);
    }
}
GradationToolResult apply_gradation(DocumentData& data, const GradationToolSettings& settings, GradationAxisPacket axis,
                                    GradationVectorOptions options,
                                    const std::optional<FrozenVectorToolSelection>& selection, std::stop_token stop) {
    try {
        return vector_gradation_detail::apply(data, settings, axis, options, selection ? &*selection : nullptr, stop);
    } catch (const std::exception& error) {
        return interruption(stop, error);
    }
}
GradationToolSession::GradationToolSession(Document& document, GradationToolSettings settings)
    : GradationToolSession(document, std::move(settings), GradationVectorOptions{}) {
}
GradationToolSession::GradationToolSession(Document& document, GradationToolSettings settings,
                                           GradationVectorOptions options)
    : document_(&document), target_(document.data.active_plane()), settings_(std::move(settings)),
      vector_options_(options), vector_target_(vector_gradation_detail::target(document.data)),
      generation_(document.state_generation()), selection_generation_(document.region_selection_generation()) {
    if (document.has_floating_selection() ||
        (vector_target_ &&
         (document.has_frame_move() || document.has_vanishing_point_move() || document.has_floating_transform())) ||
        !can_apply_gradation(document.data))
        throw std::invalid_argument("GRAD requires a settled supported raster target");
    material_gate(settings_);
    if (settings_.stops.size() > gradation_max_stops)
        throw std::length_error("GRAD captured stop metadata exceeds limits");
    if (vector_target_) {
        vector_gradation_detail::admit_capture(document.data);
        if (!vector_shape_gradation_detail::target(document.data) && (options.app_flags & 1) &&
            document.region_selection.state != SelectionLayerState::Cleared) {
            if (document.region_selection.state == SelectionLayerState::VectorIndicated)
                throw std::invalid_argument("GRAD state4 requires actual frozen selection cache");
            auto common = document.data.layers[std::size_t(document.data.current_layer)].common;
            common.width = document.data.base.width();
            common.height = document.data.base.height();
            common.resolution = document.data.base.dpi;
            vector_selection_ = prepare_gradation_vector_tool_selection(
                document.region_selection, common,
                selection_carrier_dpi(document.region_selection, document.data.base.dpi));
            vector_gradation_detail::admit_capture(document.data, &*vector_selection_);
        }
    }
    captured_ =
        vector_shape_gradation_detail::target(document.data) ? modal_detail::frozen(document.data, {}) : document.data;
    selection_ = document.region_selection;
    if (vector_shape_gradation_detail::target(captured_) && !current())
        throw std::runtime_error("GRAD source changed during capture");
}
GradationToolSession::GradationToolSession(Document& document, GradationToolSettings settings,
                                           FrozenVectorToolSelection packet, GradationVectorOptions options)
    : document_(&document), target_(document.data.active_plane()), settings_(std::move(settings)),
      vector_options_(options), vector_selection_(std::move(packet)), vector_target_(true),
      generation_(document.state_generation()), selection_generation_(document.region_selection_generation()) {
    if (document.has_floating_selection() || document.has_frame_move() || document.has_vanishing_point_move() ||
        document.has_floating_transform() || !vector_gradation_detail::target(document.data))
        throw std::invalid_argument("GRAD frozen selection requires settled vector Paint target");
    material_gate(settings_);
    if (settings_.stops.size() > gradation_max_stops)
        throw std::length_error("GRAD captured stop metadata exceeds limits");
    if (vector_shape_gradation_detail::target(document.data))
        throw std::invalid_argument("Shape GRAD does not consume a spatial selection packet");
    if (!vector_selection_->matches_source(document.region_selection))
        throw std::invalid_argument("GRAD packet does not match actual selection witness");
    vector_gradation_detail::admit_capture(document.data, &*vector_selection_);
    captured_ = document.data;
    selection_ = document.region_selection;
}
bool GradationToolSession::current() const noexcept {
    if (!document_ || document_->state_generation() != generation_ ||
        document_->region_selection_generation() != selection_generation_ || document_->has_floating_selection() ||
        (vector_target_ && (document_->has_frame_move() || document_->has_vanishing_point_move() ||
                            document_->has_floating_transform())) ||
        document_->region_selection != selection_ || document_->data.current_layer != captured_.current_layer ||
        document_->data.layers.size() != captured_.layers.size() || document_->data.active_plane() != target_ ||
        !can_apply_gradation(document_->data))
        return false;
    const auto& now = document_->data.layers[std::size_t(captured_.current_layer)];
    const auto& old = captured_.layers[std::size_t(captured_.current_layer)];
    if (vector_shape_gradation_detail::target(captured_))
        return vector_shape_gradation_detail::target(document_->data) &&
               modal_detail::data_same(document_->data, captured_);
    if (vector_target_)
        return vector_gradation_detail::target(document_->data) && vector_gradation_detail::same_owner(now, old) &&
               document_->data.base.dpi == captured_.base.dpi &&
               same_lengths(document_->data.base.lengths, captured_.base.lengths) &&
               (!vector_selection_ || vector_selection_->matches_source(document_->region_selection));
    const auto& before = *captured_.active_plane()->raster;
    const auto& raster = *target_->raster;
    return now.current_plane == old.current_plane && now.planes.size() == old.planes.size() &&
           same_common(now.common, old.common) && same_common(target_->common, captured_.active_plane()->common) &&
           raster.width == before.width && raster.height == before.height && raster.depth == before.depth &&
           raster.color_order == before.color_order && raster.resolution == before.resolution &&
           raster.tiles == before.tiles && document_->data.base.dpi == captured_.base.dpi &&
           same_lengths(document_->data.base.lengths, captured_.base.lengths);
}
void GradationToolSession::cancel() noexcept {
    terminal_ = true;
    geometry_.reset();
    document_ = nullptr;
    target_ = nullptr;
    static_assert(std::is_nothrow_move_assignable_v<DocumentData>);
    captured_ = DocumentData{};
    selection_ = {};
    vector_selection_.reset();
}
GradationToolResult GradationToolSession::reject(const char* error, bool stale) {
    cancel();
    GradationToolResult result;
    result.error = error;
    result.stale = stale;
    return result;
}
GradationToolResult GradationToolSession::update(GradationAxisPacket axis, std::stop_token stop) {
    try {
        if (terminal_)
            return reject("GRAD session has ended");
        if (!current())
            return reject("GRAD captured target changed", true);
        poll(stop);
        (void)Sampler(axis, settings_.type);
        poll(stop);
        geometry_ = axis;
        GradationToolResult result;
        result.handled = result.accepted = true;
        return result;
    } catch (const std::exception& error) {
        cancel();
        return interruption(stop, error);
    }
}
GradationToolResult GradationToolSession::finish(std::stop_token stop) {
    return finish(settings_, stop);
}
GradationToolResult GradationToolSession::finish(const GradationToolSettings& release_provider, std::stop_token stop) {
    struct Cleanup {
        GradationToolSession& session;
        ~Cleanup() { session.cancel(); }
    } cleanup{*this};
    bool publication_stale{};
    try {
        if (terminal_)
            return reject("GRAD session has ended");
        if (!current())
            return reject("GRAD captured target changed", true);
        poll(stop);
        GradationToolResult empty;
        empty.handled = true;
        if (!geometry_)
            return empty;
        // Validate borrowed live metadata before any owning stop-vector copy.
        // Vector Add is dormant; raster retains its native Add0/1 gate.
        provider_gate(release_provider, !vector_target_);
        GradationToolSettings provider{release_provider.stops, settings_.type, settings_.angle_lock,
                                       release_provider.add, settings_.dither_choice};
        if (vector_target_) {
            vector_gradation_detail::admit_capture(document_->data, vector_selection_ ? &*vector_selection_ : nullptr);
            const bool shape = vector_shape_gradation_detail::target(captured_);
            auto candidate = shape ? captured_ : document_->data;
            auto result = apply_gradation(candidate, provider, *geometry_, vector_options_, vector_selection_, stop);
            if (!current())
                return reject("GRAD captured vector target changed during preparation", true);
            const bool shape_history = shape && captured_.active_plane()->common.flags[3] != 0;
            if (!result.error.empty() || result.cancelled || (!result.storage_changed && !shape_history))
                return result;
            const auto& owner = captured_.layers[std::size_t(captured_.current_layer)].common;
            result.document_damage = shape && (result.history_dirty.width <= 0 || result.history_dirty.height <= 0)
                                         ? Rect{}
                                         : damage(result.history_dirty, owner);
            poll(stop);
            if (!current())
                return reject("GRAD captured vector target changed before publication", true);
            if (!shape_history && (result.history_dirty.width <= 0 || result.history_dirty.height <= 0)) {
                document_->publish_prepared_without_history(std::move(candidate), generation_, stop);
                return result;
            }
            const auto r = result.history_context;
            const auto raw = r.left < r.right && r.top < r.bottom
                                 ? std::optional{std::array<std::int32_t, 4>{r.left, r.top, r.right, r.bottom}}
                                 : std::nullopt;
            document_->publish_vector_tool_content(
                std::move(candidate), "Gradation", generation_, [&] { return current(); }, raw, stop);
            result.history_recorded = true;
            return result;
        }
        auto projected = selection_;
        const auto& owner = captured_.layers[std::size_t(captured_.current_layer)].common;
        if (projected.state == SelectionLayerState::Cleared) {
            const auto size = selection_carrier_size(projected, captured_.base.width(), captured_.base.height());
            projected.bounds = {0, 0, size[0], size[1]};
            projected.state = SelectionLayerState::Rectangle;
            projected.mask.reset();
        } else if (projected.state == SelectionLayerState::FullPlane ||
                   projected.state == SelectionLayerState::Rectangle) {
            projected.state = SelectionLayerState::Rectangle;
            projected.mask.reset();
        } else if (projected.state == SelectionLayerState::Mask ||
                   projected.state == SelectionLayerState::VectorIndicated)
            (void)selection_carrier_size(projected, captured_.base.width(), captured_.base.height());
        else
            throw std::invalid_argument("Unsupported GRAD selection state");
        const auto selection =
            project_selection(projected, {owner.x, owner.y}, target_->raster->width, target_->raster->height);
        if (!selection)
            throw std::invalid_argument("GRAD selection projection is unavailable");
        auto candidate = *document_;
        auto before = candidate.data;
        auto result = apply_gradation(candidate.data, provider, *geometry_, selection, stop);
        if (!result.performed)
            return result;
        result.document_damage = damage(result.dirty, owner);
        candidate.commit(std::move(before), "Gradation", HistorySelection::PreserveCurrent);
        result.history_recorded = true;
        poll(stop);
        if (!current())
            return reject("GRAD captured target changed before publication", true);
        static_assert(std::is_nothrow_swappable_v<Document>);
        std::swap(*document_, candidate);
        return result;
    } catch (const std::exception& error) {
        auto result = interruption(stop, error);
        result.stale = publication_stale || !current();
        return result;
    }
}
}  // namespace retas
