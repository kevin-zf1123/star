#pragma once
#include "raster_stroke.hpp"

namespace retas {
// One ERAS parameter set. Vector mode remains caller-owned configuration;
// the ordinary raster branch does not consume or reject its raw value.
struct EraserSettings {
    double width_mm{3.0};
    std::int32_t width_px{30};
    bool pressure_on{}, sync_view_scale{};
    std::int32_t vector_eraser_type{}, pattern_raw{1};
};
// Produces a geometry/sampling packet for decoded raster families, including
// alpha-only targets and captured view constraints. The consumer selects
// direct or deferred multi-target transfer and owns the CAreaMask writeback.
// Width, view-scale adjustment and Alt narrowing each round to float at the
// native store boundary. View scale uses 4096 as its unit value.
RasterStrokeRuntime configure_eraser_stroke(const EraserSettings&, const RasterStrokeTargetContext&,
                                            std::int32_t view_scale_fixed = 4096, bool alt = false);
}  // namespace retas
