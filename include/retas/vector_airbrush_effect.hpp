#pragma once
#include "airbrush_effect.hpp"
#include "vector_geometry.hpp"

namespace retas {
struct VectorAirbrushEffectRequest {
    AirbrushEffectSettings settings;
    bool use_millimeters{};
    // Absent resolves to Document application flags, or selection.vector_flags
    // for the data-only entry point. Bit0 selects the actual selection route.
    std::optional<std::uint32_t> app_flags;
};
struct VectorAirbrushEffectResult : AirbrushEffectResult {
    std::size_t regions{}, color_classes{};
    VectorBounds texture_window, history_window;
    bool history_recorded{}, stale{};
};
// 66D990 query: visible operable Paint212/Select208, visible Paint child.
// Busy, marked, opacity and child scope are not query gates.
bool can_apply_vector_airbrush_effect(const DocumentData&) noexcept;
// 5E53B0: actual materials at normal1; <=250 Color64 classes use original
// profile means, >250 use actual pixels. No Region cutting or topology repair.
// Dirty is owner-local Q; texture_window is final W; history_window is raw W
// before the Paint history binder adds its own16-unit halo. Atomic on failure.
VectorAirbrushEffectResult apply_vector_airbrush_effect(DocumentData&, const VectorAirbrushEffectRequest&,
                                                        const RegionSelection& selection = {}, std::stop_token = {});
// Publishes one partial native Paint history entry, including Select208.
VectorAirbrushEffectResult execute_vector_airbrush_effect(Document&, const VectorAirbrushEffectRequest&,
                                                          std::stop_token = {});
}  // namespace retas
