#pragma once
#include "retas/vector_geometry.hpp"
#include <optional>
#include <span>

namespace retas::brush {
// Values are in native owner coordinates (sixteenths of a pixel). Keeping
// the selector and original order avoids reversing width parameters twice.
struct WidthKey {
    std::int32_t id{};
    std::uint32_t parameter_bits{}, scale_bits{};
    bool operator==(const WidthKey&) const = default;
};
struct NativeSpan {
    std::int32_t model{}, subcurve{}, selector{}, vertex_a{}, vertex_b{};
    std::int32_t x0{}, y0{}, control_x{}, control_y{}, x1{}, y1{};
    bool linear{}, fixed_width{};
    std::vector<WidthKey> width;
    bool operator==(const NativeSpan&) const = default;
};
struct NativeStroke {
    std::int32_t line{};
    std::uint32_t half_width_bits{};
    std::uint64_t color{};
    std::vector<NativeSpan> spans;
    bool operator==(const NativeStroke&) const = default;
};
std::vector<NativeStroke> drawing_strokes(const Layer& owner, std::size_t plane);

// Read-only inspection uses the stored span direction and owner grid. Indices
// refer to the supplied projection. Equal distances keep the first span.
struct StrokeHit {
    std::size_t stroke{}, span{};
    double parameter{};
};
VectorPoint point_on_span(const NativeSpan&, double parameter);
std::optional<StrokeHit> nearest_span(std::span<const NativeStroke>, VectorPoint owner_grid);
}  // namespace retas::brush
