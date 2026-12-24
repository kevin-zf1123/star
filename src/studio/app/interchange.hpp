#pragma once
#include "image_export.hpp"

namespace retas::studio::interchange {
Bytes drawing(still::Source, bool dga);
Bytes csv(const ScoreData&, ScoreBank, NativePreferenceEncoding);
struct Scene {
    struct Frame {
        DrawingId drawing;
        StageSample sample;
        auto operator<=>(const Frame&) const = default;
    };
    struct Cell {
        std::size_t row, count, number;
    };
    struct Level {
        std::string name;
        std::vector<Frame> pictures;
        std::vector<Cell> cells;
    };
    int width{}, height{}, frames{};
    double fps{}, dpi{};
    std::vector<Level> levels;
    std::map<DrawingId, still::Source> sources;
    static Scene capture(const Project&, ScoreBank);
    void write(const std::filesystem::path&) const;
};
}  // namespace retas::studio::interchange
