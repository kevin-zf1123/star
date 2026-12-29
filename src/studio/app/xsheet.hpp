#pragma once
#include "retas/studio/project.hpp"
#include <spiderui/ui.hpp>
#include <map>
#include <chrono>
#include <vector>
namespace retas::studio {
struct SheetAddress {
    ScoreBank bank{ScoreBank::Derived};
    std::size_t track{}, frame{};
    bool operator==(const SheetAddress&) const = default;
};
enum class FillMode { Sequence, Inbetweens, Repeat, Transfer, Format, Drawings };
enum class CuePage { Dialogue, Camera, Direction, Audio };
struct CueDraft {
    CuePage page{};
    std::size_t frame{}, end{};
    std::string first, last, text, error;
    std::uint64_t serial{}, generation{};
    std::optional<std::size_t> index;
    unsigned kind{}, lane{}, width{1};
    bool read_only{}, overwrite{};
};
enum class SheetDisplay { Grid, Original, Compare };
struct PagePose {
    double zoom{1};
    spiderui::Point pan{};
    double rotation{};
    bool mirror_x{}, mirror_y{};
};
struct SheetReader {
    bool original{};
    std::size_t page{};
    PagePose pose;
    spiderui::Point previous{};
};
struct SheetView {
    struct TrackName {
        ScoreBank bank{};
        std::optional<std::size_t> row;
        std::size_t page{};
        std::uint64_t serial{}, revision{}, timing{};
        StageId parent{};
        spiderui::Id panel{};
        std::string title, error;
        bool focus{true};
    };
    std::optional<TrackName> track_name;
    bool open{}, select_touch{}, select_references{}, focus_entry{}, dialog{}, overwrite{};
    std::size_t first_frame{}, first_track{}, visible_frames{1}, visible_tracks{1};
    bool show_cues{true};
    std::optional<CueDraft> cue;
    SheetDisplay display{SheetDisplay::Grid};
    std::map<spiderui::Id, SheetReader> readers;
    SheetAddress anchor{}, cursor{};
    std::optional<SheetAddress> previous_tap;
    std::chrono::steady_clock::time_point tapped{};
    struct Drag {
        spiderui::Point start{};
        std::size_t frame{}, track{};
        bool pan{}, moved{}, extend{}, handle{}, mark{};
        std::optional<CuePage> lane;
        SheetAddress original{};
    };
    std::optional<Drag> drag;
    NumberingOrder numbering{NumberingOrder::Appearance};
    FillMode operation{};
    std::vector<std::vector<Exposure>> clipboard;
    int step{2};
    std::string entry, error;
    std::array<std::string, 8> fields;
    bool number_keys{}, loop{}, vector{true};
    std::size_t missing{};
    std::future<NewDrawings> adding;
};
}  // namespace retas::studio
