#pragma once
#include "operations.hpp"
namespace retas {
enum class SpuitSource : std::int32_t {
    TopmostPlane = 0,
    SelectedPlane = 1,
    Display = 2,
    LightTable = 3,
};
struct SpuitSettings {
    std::int32_t get_from{1};
    auto operator<=>(const SpuitSettings&) const = default;
};
struct SpuitSample {
    std::optional<Pixel> color;
    std::string error;
};
// Read-only plane-color sources. Display and Light Table are view-owned and
// have separate adapters. A returned color is the raw sample before the
// current-color service's UseAlpha normalization.
SpuitSample sample_spuit_planes(const DocumentData& document, SpuitSource source, Point document_point, bool use_alpha,
                                bool vector_anti_alias = true);
}  // namespace retas
