#pragma once
#include "document.hpp"
#include <stop_token>

namespace retas {
struct AirbrushEffectSettings {
    double effect_size_mm{1.0};
    std::int32_t effect_size_px{10};
    auto operator<=>(const AirbrushEffectSettings&) const = default;
};
struct AirbrushEffectResult {
    bool handled{}, performed{}, cancelled{};
    std::size_t changed_pixels{};
    Rect dirty{};
    std::string error;
};
bool can_apply_airbrush_effect(const DocumentData&) noexcept;
// EDIT_AIRBRUSH menu operation, distinct from the ABEF point-list tool.
// Work, selection and returned damage use the current raster owner's local
// coordinates. Selection gates both source samples and destination centers.
// Only normal, marked, visible, same-DPI 32/64-bit rasters are supported.
// The pre-halo accepted Q is damage; W expands Q by radius+1 for sampling.
// Failed/cancelled work is atomic; history publication belongs to the caller.
// Check the sampling area and touched tile storage before materialization.
AirbrushEffectResult apply_airbrush_effect(DocumentData&, const AirbrushEffectSettings&, bool use_millimeters,
                                           const std::optional<Rect>& owner_work = {},
                                           const std::optional<RasterSelection>& selection = {},
                                           std::stop_token stop = {});
}  // namespace retas
