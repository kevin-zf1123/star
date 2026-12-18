#pragma once
#include "retas/preview.hpp"
#include "retas/score.hpp"
#include <map>
#include <optional>

namespace retas::studio {
// The two banks can have identically named tracks. Preserve native bytes so
// that invalid text and duplicate names still identify independent rows.
struct TrackKey {
    ScoreBank bank{};
    Bytes name;
    std::size_t occurrence{};
    auto operator<=>(const TrackKey&) const = default;
};
inline TrackKey track_key(ScoreBank bank, const std::vector<ScoreLayer>& rows, std::size_t row) {
    TrackKey key{bank, rows.at(row).name};
    for (std::size_t i=0; i<row; ++i)
        if (rows[i].name == key.name) ++key.occurrence;
    return key;
}
struct TrackAppearance {
    // Unset follows the authored visibility, including changes in the sheet.
    std::optional<bool> visible;
    unsigned opacity{100};
    PreviewReferenceMode mode{PreviewReferenceMode::Color};
    std::optional<unsigned> tint;
    bool operator==(const TrackAppearance&) const = default;
};
using TrackMix = std::map<TrackKey, TrackAppearance>;
} // namespace retas::studio
