#pragma once
#include "retas/line_curve_tool.hpp"
namespace retas::vector_draw_history_detail {
struct DrawingChange;
}
namespace retas::vector_line_curve_detail {
// Ordinary VertLine and Border-owned pure Line targets, independent of raster.
bool target(const DocumentData&) noexcept;
bool ready(const DocumentData&) noexcept;
// No-allocation guard before the public gesture captures DocumentData.
void admit_capture(const DocumentData&, const FrozenVectorLineSelection* selection = nullptr);
LineCurveToolResult apply(DocumentData&, const LineCurveRawDraft&, const VectorLineCurveMaterial&,
                          const std::optional<RasterSelection>&, std::stop_token,
                          vector_draw_history_detail::DrawingChange* history = nullptr);
LineCurveToolResult apply_selected(DocumentData&, const LineCurveRawDraft&, const VectorLineCurveMaterial&,
                                   const FrozenVectorLineSelection&, std::stop_token,
                                   vector_draw_history_detail::DrawingChange* history = nullptr);
}  // namespace retas::vector_line_curve_detail
