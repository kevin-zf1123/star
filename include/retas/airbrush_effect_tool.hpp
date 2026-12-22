#pragma once
#include "airbrush_effect.hpp"
#include <span>

namespace retas {
struct AirbrushEffectSamplePair {
    Point point;
    Pixel color;  // Captured native 16-bit lanes, in click order.
};
struct AirbrushEffectToolResult : AirbrushEffectResult {
    bool accepted{}, stale{};
    // Document-space tight damage, with native active-tool right/bottom +1.
    Rect document_damage{};
};
// ABEF lower operation. Points are target-owner-local; colors are frozen at
// capture. The temporary exact-color connected mask is formed before area
// selection cleanup. Normal same-DPI 32/64-bit rasters only; no history here.
// Colors represent actual captured source samples: every lane on a 32-bit
// target must be a multiple of 257; noncanonical pairs are rejected before
// scratch allocation or mutation. A 64-bit target admits all 16-bit lanes.
// <=250 supplied pairs match the ordered captured color classes; >250 uses
// the native direct scratch fallback. At most 16 Mi source pixels and 4096
// pairs are admitted as a clean-room resource policy.
AirbrushEffectResult apply_airbrush_effect_points(DocumentData&, std::span<const AirbrushEffectSamplePair>,
                                                  int radius_pixels,
                                                  const std::optional<RasterSelection>& area_selection = {},
                                                  std::stop_token stop = {});

// View-independent functional ABEF session, bound to one Document/target.
// Inputs and nudge deltas use document coordinates. There is no continuous
// pointer stream: move never appends, and finish is the only publication.
// The caller must keep Document alive and use its APIs for edits during the
// session. Direct raster writes through Raster::set_pixel are detected too.
class AirbrushEffectToolSession {
    Document* document_{};
    const Plane* target_{};
    DocumentData captured_;
    RegionSelection selection_;
    AirbrushEffectSettings settings_;
    bool metric_{}, terminal_{};
    std::uint64_t generation_{}, selection_generation_{};
    std::vector<AirbrushEffectSamplePair> samples_;
    bool current() const noexcept;
    AirbrushEffectToolResult reject(const char*, bool stale = false);

public:
    AirbrushEffectToolSession(Document&, AirbrushEffectSettings, bool use_millimeters);
    AirbrushEffectToolSession(const AirbrushEffectToolSession&) = delete;
    AirbrushEffectToolSession& operator=(const AirbrushEffectToolSession&) = delete;
    AirbrushEffectToolResult append(Point document_point, std::stop_token stop = {});
    AirbrushEffectToolResult move(Point document_point, std::stop_token stop = {});
    // A sole point is cancelled; otherwise pop exactly one point/color pair.
    AirbrushEffectToolResult remove_last();
    AirbrushEffectToolResult escape() { return remove_last(); }
    AirbrushEffectToolResult nudge(Point document_delta);
    AirbrushEffectToolResult finish(std::stop_token stop = {});
    // Native finalization consumes the current provider and application unit.
    AirbrushEffectToolResult finish(AirbrushEffectSettings, bool use_millimeters, std::stop_token stop = {});
    void cancel() noexcept;
    bool active() const noexcept { return !terminal_ && !samples_.empty(); }
    bool finished() const noexcept { return terminal_; }
    std::span<const AirbrushEffectSamplePair> samples() const noexcept { return samples_; }
    const AirbrushEffectSettings& settings() const noexcept { return settings_; }
};
}  // namespace retas
