#pragma once
#include "retas/shape_tool.hpp"

namespace retas::vector_shape_detail {
struct OutlineContours {
    VectorFaceGeometry outer;
    std::optional<VectorFaceGeometry> inner;
    bool color_inner{};
    float raw_half_width{};
};
// 560880 consumes runtime F32 half-width, truncates it before adding/subtracting
// raw radii, and emits a second primitive only when BOTH inset radii exceed4.
// These are the exact5CE0C0/5CE3F0/5CE6D0 null-Line-sink primitives; the Paint
// producer creates their distinct opposite-side Regions, not stroked LC ink.
OutlineContours outline_contours(const ShapeToolSettings&, ShapeGeometryPacket, double owner_dpi, bool use_millimeters,
                                 std::stop_token = {});
ShapeToolResult outline(DocumentData&, const ShapeToolSettings&, ShapeGeometryPacket, bool use_millimeters,
                        std::stop_token = {}, const FrozenVectorToolSelection* selection = nullptr);
}  // namespace retas::vector_shape_detail
