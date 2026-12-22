#include "retas/eraser_pixels.hpp"
#include "raster_stroke_pixels_internal.hpp"

namespace retas {

RasterStrokePixelResult eraser_stroke_pixels(Raster& target, Point center, const RasterStrokeDab& dab,
                                             const std::optional<RasterSelection>& selection, std::stop_token stop) {
    if (dab.hardness != 100 || dab.antialias || target.width < 0 || target.height < 0) {
        RasterStrokePixelResult result;
        result.handled = false;
        result.error = "Eraser requires valid raster dimensions and a hard non-antialiased dab";
        return result;
    }
    // 540EE0 ->5E8970 has no16/24 destination case. The deferred multi-plane
    // CAreaMaskOp route uses Set1BitColor instead and is handled separately.
    if ((target.depth == 16 || target.depth == 24) && dab.terminal != RasterStrokeTerminal::AlphaCopy)
        return {};
    // sub_53C8B0's normal-target token is 0x0000FFFFFFFFFFFF (fixed ASM
    // 520031–520045); sub_543C90 case2 reaches the mask transfer/writeback.
    // Reuse the exact integer CircleFill/Square geometry and atomic staging.
    // Base immediately replaces the sample, so zero source alpha must NOT be
    // routed through Blend, which would turn this operation into a no-op.
    static_assert(Pixel{} == Pixel{65535, 65535, 65535, 0});
    auto overwrite = dab;
    if (overwrite.terminal != RasterStrokeTerminal::AlphaCopy)
        overwrite.terminal = RasterStrokeTerminal::Base;
    return clear_raster_stroke_pixels(target, center, overwrite, selection, stop);
}

}  // namespace retas
