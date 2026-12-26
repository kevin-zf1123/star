#pragma once
#include "retas/studio/project.hpp"
#include <algorithm>
namespace retas::studio {
// Delivery copies can carry a raster fallback. A working-file conversion
// would also advance the saved revision and lose the only editable binding.
inline void check_flattened_target(std::span<const Drawing> drawings) {
    for (const auto& d : drawings)
        if (!d.pinned && d.document &&
            std::ranges::any_of(d.document->data.layers, [](auto& l) { return bool(l.provider_object); }))
            throw std::invalid_argument("spider.pluginObjects");
}
}  // namespace retas::studio
