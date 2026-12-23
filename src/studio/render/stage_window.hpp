#pragma once
#include "retas/studio/stage.hpp"

namespace retas::studio {
// The camera still samples in full canvas coordinates. Only the supplied
// pixel buffer is cropped, so fractional phases are identical at tile edges.
void resample_exposure_window(std::span<const PreviewPixel> source, int sw, int sh, int left, int top,
                              std::span<PreviewPixel> target, int width, int height, const StageSample&,
                              std::stop_token = {});
}  // namespace retas::studio
