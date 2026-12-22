#pragma once
#include "retas/document.hpp"

namespace retas {
struct RulerAxis {
    Length origin;
    double dpi{144};  // BaseInfo::dialog_dpi, distinct from actual page DPI.
    int extent{};
    double scale{1}, offset{};
    // Set only for an exactly representable native viewport. Other Canvas
    // projections keep their continuous scale/offset extension.
    std::optional<int> native_zoom_units{4096};
    bool reverse{};
    int page_size{};
};
struct RulerTick {
    int position{}, millimeters{}, length{};
    bool major{};
    bool operator==(const RulerTick&) const = default;
};
int ruler_pixel_position(int pixel, const RulerAxis&);
// 22px viewport Measure ruler, not the document's primary Ruler layer.
// Native has two passes and deliberately emits the zero tick twice.
std::vector<RulerTick> ruler_ticks(const RulerAxis&);
}  // namespace retas
