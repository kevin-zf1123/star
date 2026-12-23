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
    std::size_t timeline{};
    // A drawing row has no media key. Zero is the background group and
    // positive IDs identify individual video tracks on this timeline.
    std::optional<std::uint64_t> media;
    // Folders, cameras and draft lanes do not have an Xsheet column.
    std::optional<std::uint64_t> stage;
    auto operator<=>(const TrackKey&) const = default;
};
inline TrackKey track_key(ScoreBank bank, const std::vector<ScoreLayer>& rows, std::size_t row, std::size_t timeline) {
    TrackKey key{bank, rows.at(row).name, 0, timeline};
    for (std::size_t i = 0; i < row; ++i)
        if (rows[i].name == key.name)
            ++key.occurrence;
    return key;
}
struct TrackAppearance {
    // Unset follows the authored visibility, including changes in the sheet.
    std::optional<bool> visible;
    unsigned opacity{100};
    PreviewReferenceMode mode{PreviewReferenceMode::Color};
    std::optional<unsigned> tint;
    std::optional<unsigned> position;  // Front to back among sibling rows.
    bool operator==(const TrackAppearance&) const = default;
};
using TrackMix = std::map<TrackKey, TrackAppearance>;
}  // namespace retas::studio
