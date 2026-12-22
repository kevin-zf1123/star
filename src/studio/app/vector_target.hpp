#pragma once
#include "retas/document.hpp"
#include "retas/studio/process.hpp"

namespace retas::studio {
std::optional<std::pair<std::size_t, std::size_t>> hit_art(const DocumentData&, ToolPoint,
                                                           const ProcessSettings* = nullptr);
inline bool eligible_vector(const Layer& layer, const Plane& plane) {
    return (layer.family == 0x22100000 || layer.family == 0x24400000) &&
           (plane.family == 0x21210001 || plane.family == 0x21220001) && !layer.opaque && !plane.opaque &&
           !plane.raster && layer.common.flags[1] && plane.common.flags[1] && layer.common.opacity &&
           plane.common.opacity && !layer.common.flags[0] && !plane.common.flags[0] && layer.appearance.visible() &&
           !layer.appearance.lock_alpha;
}
inline bool multiple_vectors(Tool t, const ProcessSettings& cfg) {
    return cfg.parameters.vector_all &&
           (t == Tool::Inspect || t == Tool::Push || (t == Tool::Redraw && cfg.output == Output::Redraw));
}
}  // namespace retas::studio
