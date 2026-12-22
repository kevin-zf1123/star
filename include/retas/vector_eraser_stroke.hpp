#pragma once
#include "vector_eraser_tool.hpp"
#include "viewport.hpp"
#include <span>

namespace retas {
struct StylosStrokeGuides;
struct VectorEraserStrokeSample {
    ContinuousViewPoint client;
    // Already remapped by the application's pressure curve.
    double pressure{1};
};
struct VectorEraserStrokeView {
    NativePointMap mapper;
    ViewPoint drawable_origin;
    bool physical_width{}, alt{}, minimum_width_on{};
    StylosInputPlatform input_platform{StylosInputPlatform::Win32};
    std::shared_ptr<const StylosStrokeGuides> guides;
    std::optional<NativeViewport> viewport;  // forward/inverse dirty rectangle for raster siblings
};
// Owns the completed temporary material; packet() borrows it only while this
// value lives. Input begins at the first sample and releases at the last;
// one sample is a click. Intermediate samples retain their original order.
struct FrozenVectorEraserStroke {
    BinaryMask mask;
    Rect bounds;
    float radius16{};
    std::size_t accepted_samples{};
    std::int32_t mask_scale{1};
    double mask_dpi{};
    StylosInputPlatform input_platform{StylosInputPlatform::Win32};
    VectorEraserPacket packet() const noexcept { return {bounds, &mask, mask_scale, mask_dpi, input_platform}; }
};
// Native complex ERAS single active Line with a fresh Temp carrier whose
// dimensions cover both page and owner. Owner positions are mapped locally. The frozen packet can also
// borrow a carrier with independent dimensions and DPI. Square/Circle consume the actual TempPen mask, including pressure,
// view scale and Alt radius stores. Global minimum width affects Circle only.
// Whole/Trim on Paint212/221 uses a native4x carrier: Square clamps mask radius2
// after pressure, Circle forces raw9.6 independently of global minimum.
// Select208/Paint child keeps the native1x carrier: Square has no floor,
// Circle honors the captured global minimum. Group selection cleanup visits
// only mapped working pixels inside the actual source carrier and optimizes blocks.
// Current owner children must all be typed Paint; unrelated layers stay intact.
// Preparation changes no document.
// Invalid input/resource limits/cancellation throw before returning a value.
FrozenVectorEraserStroke prepare_vector_eraser_stroke(const DocumentData&, const EraserSettings&,
                                                      std::span<const VectorEraserStrokeSample>,
                                                      const VectorEraserStrokeView& = {}, std::stop_token = {});
VectorEraserResult apply_vector_eraser_stroke(DocumentData&, const EraserSettings&,
                                              std::span<const VectorEraserStrokeSample>,
                                              const VectorEraserStrokeView& = {}, std::stop_token = {});
// One preparation and one release transaction; no preview event publishes or
// adds history. Floating/transform/frame/vanishing sessions must be settled.
// Document selection states2/3/4 clean the actual tool mask before release;
// states0/1 bypass cleanup. Preparation/data apply have no runtime selection.
VectorEraserResult execute_vector_eraser_stroke(Document&, const EraserSettings&,
                                                std::span<const VectorEraserStrokeSample>,
                                                const VectorEraserStrokeView& = {}, std::stop_token = {});
// Stylos freezes the ordered target list and size settings at press. Selection
// cleanup uses the live selection on release. All items belong to one gesture.
std::vector<std::size_t> stylos_vector_eraser_targets(const DocumentData&);
VectorEraserResult execute_stylos_vector_eraser(Document&, const EraserSettings&,
                                                std::span<const VectorEraserStrokeSample>,
                                                const VectorEraserStrokeView&, std::span<const std::size_t> targets,
                                                std::stop_token stop = {},
                                                const std::function<void(const DocumentData&)>& prepare_display = {});

}  // namespace retas
