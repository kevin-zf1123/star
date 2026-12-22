#pragma once
#include "document.hpp"

namespace retas {
struct MovePlaneOutcome {
    bool handled{true}, performed{}, floating_settled{};
    std::size_t layer{}, source_plane{}, destination_plane{}, raster_items{};
    Rect history_region;
};
// Public40077 / local9012. Query and execution intentionally select different
// owners: the current owner for query, the first PaintMono/PaintGrad for execution.
bool can_move_plane(const DocumentData&, const RegionSelection&) noexcept;
}  // namespace retas
