#pragma once
#include "raster_stroke.hpp"

namespace retas {
struct SelectTraceSettings {
    std::int32_t create_type{}, move_image{}, validation_mode{}, expand_on{};
    double expand_mm{0.2};
    std::int32_t expand_px{2};
    double width_mm{3.0};
    std::int32_t width_px{30};
    bool pressure_on{}, sync_view_scale{};
    std::int32_t pattern_raw{1};
    bool operator==(const SelectTraceSettings&) const = default;
};
// Pure SLTR width/pattern packet for the selection carrier, independent of
// active artwork eligibility. Only the selected width unit is consumed; view
// scale is consumed only with SyncViewScale. Shared selection/Expand fields
// remain stored configuration and do not expand the generated stroke here.
// TraceStrokeSession owns SLTR's distinct literal1/0 release-pressure rule.
RasterStrokeRuntime configure_trace_stroke(const SelectTraceSettings&, double owner_dpi, bool use_mm,
                                           std::int32_t view_scale_fixed = 4096);
}  // namespace retas
