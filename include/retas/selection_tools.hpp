#pragma once
#include "selection.hpp"
#include <cstdint>

namespace retas {
struct DocumentData;
struct SelectRectSettings {
    std::int32_t create_type{}, move_image{}, validation_mode{}, expand_on{};
    double expand_mm{0.2};
    std::int32_t expand_px{2}, shape_type{}, hv_rate_lock{};
    double rate_width{1}, rate_height{1};
    std::int32_t start_center{}, use_rotate{}, angle_lock{};
    bool operator==(const SelectRectSettings&) const = default;
};
// Selection-carrier geometry, independent of artwork family/depth/DPI.
// Rectangle and ellipse use the shared native raw16 geometry consumer.
struct SelectionShapeMask {
    Rect bounds;
    std::shared_ptr<const BinaryMask> mask;
};
SelectionShapeMask selection_shape_mask(const SelectRectSettings&, Point center, Point radii, float angle_degrees,
                                        const RegionSelection&, int page_width, int page_height, double dpi);
Point selection_ratio_point(Point anchor, Point cursor, double height_over_width);
// Shared568E80 arrow mapping: view mirrors, inverse rotation, native unit-step
// diagonal boost and floor(+0.5). Shift steps use truncation instead.
std::array<int, 2> selection_nudge_delta(int dx, int dy, int view_degrees, bool mirror_x, bool mirror_y);
// Tool/SelectLassoTool. Keep the raw persisted fields distinct from the
// effective modifier-selected mode and the transient point-list session.
struct SelectLassoSettings {
    std::int32_t create_type{}, move_image{}, validation_mode{};
    std::int32_t expand_on{};
    double expand_mm{0.2};
    std::int32_t expand_px{2}, lasso{1};
    bool operator==(const SelectLassoSettings&) const = default;
};
// ShrinkType source-aware direct-mask validator. Canonical seven-depth
// rasters and certified vector owner helpers; DPI does not resample the mask; mode 0 and native no-target/special-family gates bypass processing.
// Success replaces mask/bounds atomically; false leaves both unchanged.
// Actual first-pass Fast samples require readable tiles, rather than inventing
// native missing-tile colors. Unsupported input or resource exhaustion throws.
bool validate_selection_mask(const DocumentData&, const RegionSelection&, int validation_mode, Rect&, BinaryMask&);
}  // namespace retas
