#include "vector_shape_outline.hpp"
#include "vector_shape_paint.hpp"
#include "retas/vector_path_builder.hpp"
#include <limits>

namespace retas::vector_shape_detail {
namespace {
int radius(std::int32_t value, int width, bool outer) {
    const auto result = std::int64_t(value) + (outer ? width : -std::int64_t(width));
    if (result < INT32_MIN || result > INT32_MAX)
        throw std::invalid_argument("SHAP outline radius exceeds signed32");
    return int(result);
}
}  // namespace
OutlineContours outline_contours(const ShapeToolSettings& settings, ShapeGeometryPacket packet, double dpi, bool metric,
                                 std::stop_token stop) {
    if (!settings.create_line)
        throw std::invalid_argument("Vector SHAP outline requires CreateLine");
    if (stop.stop_requested())
        throw std::runtime_error("SHAP outline cancelled");
    OutlineContours result;
    result.raw_half_width = vector_path_raw_half_width(dpi, settings.pen_width_mm, settings.pen_width_px, metric);
    const int width = int(result.raw_half_width);  // 560880 __ftol2, after F32 storage.
    ShapeToolSettings primitive = settings;
    primitive.create_line = 0;
    primitive.create_fill = 1;
    primitive.fill_color = settings.pen_color;
    auto outside = packet;
    outside.radius_x = radius(packet.radius_x, width, true);
    outside.radius_y = radius(packet.radius_y, width, true);
    // Validate the original normalized packet as well: inflation must not make
    // an invalid nonpositive source radius appear to be a valid Shape command.
    if (packet.radius_x <= 0 || packet.radius_y <= 0)
        throw std::invalid_argument("SHAP outline requires positive raw radii");
    result.outer = shape_fill_geometry(primitive, outside, dpi, stop);
    auto inside = packet;
    inside.radius_x = radius(packet.radius_x, width, false);
    inside.radius_y = radius(packet.radius_y, width, false);
    if (inside.radius_x > 4 && inside.radius_y > 4) {
        primitive.fill_color = settings.create_fill ? settings.fill_color : 0;
        result.inner = shape_fill_geometry(primitive, inside, dpi, stop);
        result.color_inner = settings.create_fill != 0;
    }
    return result;
}
ShapeToolResult outline(DocumentData& data, const ShapeToolSettings& settings, ShapeGeometryPacket packet, bool metric,
                        std::stop_token stop, const FrozenVectorToolSelection* selection) {
    auto contours = outline_contours(settings, packet, data.base.dpi, metric, stop);
    return paint_contours(data, contours.outer, contours.inner ? &*contours.inner : nullptr, contours.color_inner, stop,
                          selection);
}
}  // namespace retas::vector_shape_detail
