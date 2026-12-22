#pragma once

#include "vector_brush_stroke.hpp"
#include "vector_eraser_stroke.hpp"

namespace retas {
struct StylosStrokeGuides;

// Kept by the interactive pen until its idle timer expires. Each completed
// stroke is immediately undoable, including before the timer fires.
class StylosPenHistoryGroup {
    friend class Document;
    const Document* document_{};
    std::uint64_t generation_{}, selection_generation_{}, plane_{};
    std::array<std::int32_t, 4> bounds_{};
    std::shared_ptr<const vector_paint_history_detail::DocumentBinding> baseline_;
};

struct StylosPenSettings {
    int width_px{5};
    double width_mm{0.5};
    bool pressure{}, sampling{true};
    int sampling_level{4};
    bool sharpen_corner{}, direct_draw{};
    bool in_on{}, out_on{};
    int in_px{50}, out_px{50};
    double in_mm{5}, out_mm{5};
    bool magnet{};
    int magnet_power{2};
    StylosInputPlatform input_platform{StylosInputPlatform::Win32};
    std::shared_ptr<const StylosStrokeGuides> guides;
};

// A held pen owns its sampler, taper queues and three temporary lines.
class StylosStrokePreview {
    struct State;
    std::unique_ptr<State> state_;

public:
    StylosStrokePreview(const Layer&, const BaseInfo&, const StylosPenSettings&, const VectorBrushStrokeView&,
                        VectorBrushStrokeSample press, bool byte_mask, bool vector_antialias, bool minimum_width,
                        std::stop_token = {}, const CommonElement* attached = nullptr);
    StylosStrokePreview(const Layer&, const BaseInfo&, const EraserSettings&, const VectorEraserStrokeView&,
                        VectorEraserStrokeSample press, std::stop_token = {}, const CommonElement* attached = nullptr);
    ~StylosStrokePreview();
    const Layer& displayed_layer() const;
    bool redundant_poll(VectorBrushStrokeSample) const;
    ViewPoint origin() const;  // saved position of the page-DPI temporary backing
    // Empty optional means the packet changes no displayed geometry.
    std::optional<Raster> move(VectorBrushStrokeSample);
};

std::uint64_t stylos_eraser_preview_color(const DocumentData&, bool transparent_view, std::uint64_t transparency_color);

// PEN on a Stylos drawing or correction layer. The input packet stores
// continuous client coordinates and pressure after global pressure mapping.
bool execute_stylos_pen(Document&, const StylosPenSettings&, std::uint64_t color,
                        std::span<const VectorBrushStrokeSample>, const VectorBrushStrokeView& = {},
                        std::stop_token = {}, const std::function<void(const DocumentData&)>& prepare_display = {},
                        StylosPenHistoryGroup* group = nullptr);

}  // namespace retas
