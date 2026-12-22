#pragma once
#include "retas/line_curve_tool.hpp"
namespace retas::line_curve_detail {
Raster paint_square_mask(const Raster&, const LineCurveRawDraft&, const VectorLineCurveMaterial&,
                         const RasterSelection*, std::stop_token);
}
