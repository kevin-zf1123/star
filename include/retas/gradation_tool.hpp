#pragma once
#include "document.hpp"
#include "gradation_tool_preferences.hpp"
#include "vector_tool_selection.hpp"
#include "vector_render.hpp"
#include <stop_token>

namespace retas {
// Already lowered owner-local integer 1/16-pixel axis. Type2 minor_ratio is
// the F32 orthogonal/axis radius ratio; Type1 ignores this inactive scalar.
// View/pointer and AngleLock lowering are external; nonzero AngleLock rejects.
struct GradationAxisPacket {
    std::int32_t start_x{}, start_y{}, end_x{}, end_y{};
    float minor_ratio{1};
    bool operator==(const GradationAxisPacket&) const = default;
};
// Runtime application flag packet, separate from the persisted GRAD provider.
// Paint/Select: Bit0 selects spatial Regions; clear selects Face marks when the plane
// marker is nonzero. Shape ignores these flags and the spatial selection.
// Captured options are a modern headless ownership boundary.
struct GradationVectorOptions {
    std::uint32_t app_flags{1};
};
struct GradationToolResult {
    bool handled{}, accepted{}, performed{}, cancelled{}, stale{};
    bool storage_changed{}, history_recorded{};
    std::size_t changed_pixels{};
    // Vector dirty is native material redraw; history_dirty separately
    // is a conservative modern floor/ceil projection of the separate native
    // history-context raw bounds after16 padding; replay projection unproved.
    // Shape uses the unpadded material rectangle for both channels; entered
    // scope1 can own safe empty snapshot history even without storage changes.
    Rect dirty{}, document_damage{}, history_dirty{};
    VectorBounds history_context{};
    std::string error;
};
// Raster: marked visible nonbusy normal mode1, same-DPI editable32/64.
// Vector: native visible Paint child on Paint212/Select208 or combined Shape
// child40000002 on Shape40002000; the marked lanes
// do not gate admission. Bounded same-DPI32/64,
// nonbusy and supported Document consumer admission follow before publication.
bool can_apply_gradation(const DocumentData&) noexcept;
// Native N/D saturated-dot or full-L2 fallback, Type2 elliptic radial and
// 16x16 original dither table. Stops are finite nondecreasing, duplicates and
// positions outside0..1 retained. A single stop is constant; empty rejects.
// Output32 uses high bytes; output64 retains all words. PC53/binary64 with F32
// stores, stdlib trig; native FPU/trigonometric runtime pixels remain unverified.
Pixel gradation_tool_pixel(const GradationToolSettings&, GradationAxisPacket, std::int32_t raw_x, std::int32_t raw_y,
                           int depth);
// Native GRAD Add negative-space composition, distinct from Raster::over.
// Canonical byte-expanded lanes are required for32; all WORD lanes for64.
Pixel gradation_add_pixel(Pixel destination, Pixel gradient, int depth);
// Null selection explicitly means full target. Add0 overwrites covered pixels;
// Add1 composes the entire stored clipped rectangle, including zero-alpha
// transparent-white scratch at mask-off pixels. Does not tighten extent.
// The admitted physical tile rectangle is materialized, with no alpha pruning.
// Atomic data candidate; no history here. Nonempty rectangles are performed and
// dirty in full even for unchanged pixels, preserving native history semantics.
// DWORD difference overflow and INTMIN differences reject before allocation.
// Invalid input returns
// an error; cancellation returns cancelled and leaves data untouched.
GradationToolResult apply_gradation(DocumentData&, const GradationToolSettings&, GradationAxisPacket,
                                    const std::optional<RasterSelection>& selection = {}, std::stop_token stop = {});
// Native Paint212/Select208 Paint-child or Shape combined vector branch.
// Shape visits marked Shapes only with nonzero child scope, ignores app flags
// and spatial selection, and rejects a supplied frozen packet. Edited first
// Face and old material must belong to the current combined plane.
// For Paint/Select the optional packet is the actual
// 616950 selection result; state1 must use the GRAD-specific factory.
GradationToolResult apply_gradation(DocumentData&, const GradationToolSettings&, GradationAxisPacket,
                                    GradationVectorOptions, const std::optional<FrozenVectorToolSelection>& selection,
                                    std::stop_token stop = {});
class GradationToolSession {
    Document* document_{};
    const Plane* target_{};
    DocumentData captured_;
    RegionSelection selection_;
    GradationToolSettings settings_;
    GradationVectorOptions vector_options_;
    std::optional<FrozenVectorToolSelection> vector_selection_;
    bool vector_target_{}, terminal_{};
    std::uint64_t generation_{}, selection_generation_{};
    std::optional<GradationAxisPacket> geometry_;
    bool current() const noexcept;
    GradationToolResult reject(const char*, bool stale = false);

public:
    // Borrows Document. Type/Dither/Angle capture at press; finish(provider)
    // takes live Stops/Add only. finish(stop) uses the captured provider.
    // Raster states below use physical carrier projection. Vector state0
    // visits all nonempty-outer Regions;1 converts full carrier;2/3 use actual
    // native selection packets;4 requires the frozen cache constructor. Shape
    // instead uses existing Shape marks and ignores selection0..4; it safely
    // records one whole snapshot even for zero hits once child scope is nonzero.
    // State0 projects the complete physical carrier rectangle; an older zero
    // carrier-size snapshot uses the existing documented page-size fallback.
    // State1/2 use stored rectangles and ignore mask; state3/4 gate carrier bits.
    // Inactive Length metadata is retained and compared by raw IEEE bits for
    // stale detection, including NaN payloads and positive/negative zero.
    GradationToolSession(Document&, GradationToolSettings);
    GradationToolSession(Document&, GradationToolSettings, GradationVectorOptions);
    GradationToolSession(Document&, GradationToolSettings, FrozenVectorToolSelection, GradationVectorOptions = {});
    GradationToolSession(const GradationToolSession&) = delete;
    GradationToolSession& operator=(const GradationToolSession&) = delete;
    GradationToolResult update(GradationAxisPacket, std::stop_token stop = {});
    GradationToolResult finish(const GradationToolSettings& release_provider, std::stop_token stop = {});
    GradationToolResult finish(std::stop_token stop = {});
    void cancel() noexcept;
    bool active() const noexcept { return !terminal_ && geometry_.has_value(); }
    bool finished() const noexcept { return terminal_; }
    const std::optional<GradationAxisPacket>& geometry() const noexcept { return geometry_; }
    const GradationToolSettings& settings() const noexcept { return settings_; }
};
}  // namespace retas
