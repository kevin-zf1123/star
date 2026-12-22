#pragma once

namespace retas::studio::objects {
// ObjectSelectable uses independent flags, not the popup's row indices.
constexpr unsigned raster = 1, vector = 2, image = 4, model = 8, text = 16, frame = 32, gradient = 64, solid = 128,
                   ruler = 256, effects = 512, camera = 1024, balloon = 2048;
constexpr unsigned legacy_text_balloon = 0x10000000;
constexpr unsigned targets(unsigned input) {
    if (!(input & legacy_text_balloon))
        return input;
    input &= ~(legacy_text_balloon | balloon);
    return input & text ? input | balloon : input;
}
// Operations at a transparent point are independent of the selectable
// layer types. Leave modifiers that belong to other CSP versions intact.
constexpr unsigned switch_layer = 1, range = 8, in_layer = 16, points = 32, layers = 128, drag_model = 256,
                   parallel = 4096;
constexpr unsigned range_modes = in_layer | points | layers;
}  // namespace retas::studio::objects
