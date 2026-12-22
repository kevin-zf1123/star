#pragma once
#include "retas/studio/gesture.hpp"

namespace retas::studio {
// A staged contact owns its own document. Direct commands also need the
// material binding and the native topology in the same undo transaction.
VectorEraserResult erase_drawing(Document&, const EraserSettings&, std::span<const VectorEraserStrokeSample>,
                                 const VectorEraserStrokeView&, std::span<const std::size_t>, std::stop_token,
                                 bool staged);
class LayerEraser {
    struct Impl;
    std::unique_ptr<Impl> impl_;

public:
    LayerEraser(const Document&, const StrokeOptions&, VectorBrushStrokeSample, PenAxes = {}, bool all = true);
    ~LayerEraser();
    void feed(VectorBrushStrokeSample, PenAxes = {});
    std::optional<Patch> preview();
    bool finish(Document&, VectorBrushStrokeSample, std::optional<Patch>*, PenAxes = {});
};
}  // namespace retas::studio
