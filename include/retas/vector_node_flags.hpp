#pragma once
#include "document.hpp"
#include <stop_token>

namespace retas {
// Local9010 sets and9011 clears physical MC start/end side bits0x4/0x8.
// These descriptive names are not recovered public PaintMan command names.
struct VectorNodeFlagsSettings {
    bool set_bits{true};
    // Native app-global bit0 disables marked-curve mode. Otherwise an active
    // selection or owner scope marker enables it; planes also need that marker.
    std::uint32_t app_flags{1};
    bool operator==(const VectorNodeFlagsSettings&) const = default;
};
struct VectorNodeFlagsResult {
    bool handled{true}, performed{}, cancelled{}, storage_changed{}, history_recorded{};
    bool marked_curve_mode{};
    std::uint64_t processed_lines{}, changed_nodes{};
    Rect dirty{};  // Document pixels, including owner origin.
    std::string error;
};
// Selection is a captured runtime context. Rectangle/Mask coordinates belong
// to its carrier; origin translates them into the current Line owner's frame.
// Cleared/FullPlane contexts leave the geometric probe unconfigured. Native
// marked mode ignores clipping and selects LCs containing MC bit0x10000.
// Bounded same-DPI32/64 native221/244 owners and2121/2122 VertLine planes.
VectorNodeFlagsResult apply_vector_node_flags(DocumentData&, const VectorNodeFlagsSettings&,
                                              const RegionSelection& selection = {}, std::stop_token stop = {});
// Captures document.region_selection before staging. Every admitted LC records
// history even when its side flags already match; damage is not the admission.
VectorNodeFlagsResult execute_vector_node_flags(Document&, const VectorNodeFlagsSettings&, std::stop_token stop = {});
}  // namespace retas
