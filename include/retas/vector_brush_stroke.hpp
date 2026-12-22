#pragma once
#include "document.hpp"
#include "raster_stroke.hpp"
#include "viewport.hpp"
#include "vector_face_archive.hpp"
#include <span>
#include <stop_token>

namespace retas {
struct VectorBrushStrokeSample {
    ContinuousViewPoint client;
    double pressure{1};
    bool shift{};
};
struct VectorBrushStrokeView {
    NativePointMap mapper;
    ViewPoint drawable_origin;
    bool physical_width{};
    bool temp_byte_mask{}, vector_antialias{true}, minimum_width{};
};
struct VectorBrushStrokeResult {
    bool handled{}, accepted{}, performed{}, storage_changed{}, history_recorded{}, cancelled{}, stale{};
    // Modern conservative union of source redraw and converter/history damage,
    // in owner-local/document pixels. Native view repaint is a separate UI path.
    Rect dirty{}, document_damage{};
    // Raw16 channels: actual Temp release; original converter context; native
    // history context inflated16 only after its positive-area admission.
    VectorBounds source_dirty{}, context_dirty{}, history_dirty{};
    std::string error;
};
// BRSH mode1 Paint release: first input begins and last releases the gesture.
// Sampling OFF/ON with level1..20, fixed newest5 input average; opacity-pressure/
// fade OFF; size-pressure OFF/ON; hard100,
// signed-int32 interval (nonpositive gives zero spacing); raw Pattern1 is
// Circle, every other int32 is Square.
// Same-DPI page-sized Paint/Select32/64. Selection
// states2/3/4 clean the actual mask before tracing;0/1 bypass this cleanup.
// MaskMode1 freezes ClickColor64 from the first physical containing Face:
// a miss uses transparent0, a non-Solid disables this release's color mask.
// Conditional material merge retains requested color and native geometry/history.
// All target staging is private until the complete copy and consumer checks pass.
// Synchronous API: externally serialize the source Document/Data and every
// aliased mutable backing for the complete call. Keep borrowed settings, view,
// samples and selection stable. Do not reenter or mutate that state from an
// allocator/new-handler/stop callback. A separate thread may request stop only;
// witnesses and mask generations are limited stale checks, not synchronization
// or general structural/raw-byte ABA protection. See the Brush contract6.1.
VectorBrushStrokeResult apply_vector_brush_stroke(DocumentData&, const BrushToolSettings&, std::uint64_t color,
                                                  std::span<const VectorBrushStrokeSample>,
                                                  const VectorBrushStrokeView& = {}, const RegionSelection& = {},
                                                  std::stop_token = {});
// One settled-document release, with native positive raw converter context
// owning PreserveCurrent history independently of visible RGBA change.
VectorBrushStrokeResult execute_vector_brush_stroke(Document&, const BrushToolSettings&, std::uint64_t color,
                                                    std::span<const VectorBrushStrokeSample>,
                                                    const VectorBrushStrokeView& = {}, std::stop_token = {});
}  // namespace retas
