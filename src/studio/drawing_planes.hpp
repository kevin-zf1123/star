#pragma once
#include "retas/document.hpp"

namespace retas::studio {
// Only call on a private output snapshot. The editor uses line coverage
// with the owning drawing plane's ink, even after moving a stroke.
void resolve_drawing_inks(Layer&);

// Plane roles are archive identifiers, independent of display names, order,
// visibility and the set of pixel formats accepted by a particular tool.
// The native pen API can store the foreground swatch even on a fixed
// plane. STAR records the same pigment that the drawing plane displays.
inline bool fixed_vector_ink(const Plane& p) {
    return !p.opaque && !p.raster && p.common.flags[4] && (p.family == 0x21210001 || p.family == 0x21220001);
}
inline bool is_line_bitmap(unsigned family) {
    return family == 0x11210001 || family == 0x11220001 || family == 0x11240001;
}
inline bool is_shadow_plane(const Layer& layer, const Plane& p) {
    return layer.family == 0x10040000 && (p.family == 0x12400001 || p.family == 0x11410001);
}
inline unsigned line_bitmap_scale(const Layer& layer, const Plane& p) {
    if (!is_line_bitmap(p.family) || !p.raster || p.common.depth != 1 || layer.common.resolution <= 0 ||
        p.common.resolution != p.raster->resolution || p.raster->depth != 1 || p.raster->color_order != 0 ||
        p.common.width != p.raster->width || p.common.height != p.raster->height)
        return 0;
    if (layer.family != 0x12000200 && layer.family != 0x14002000 &&
        !((layer.family == 0x22100000 || layer.family == 0x24400000) && p.family == 0x11240001))
        return 0;
    // A merged plane can retain a different pitch. Only report a multiplier
    // when both its DPI and its actual storage agree with the owner.
    for (unsigned s : {1u, 2u, 4u, 8u}) {
        if (layer.common.resolution * s == p.common.resolution &&
            std::int64_t(layer.common.width) * s == p.raster->width &&
            std::int64_t(layer.common.height) * s == p.raster->height)
            return s;
    }
    return 0;
}
}  // namespace retas::studio
