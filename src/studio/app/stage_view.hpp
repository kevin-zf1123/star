#pragma once
#include "retas/studio/motion.hpp"
#include <spiderui/ui.hpp>
#include <optional>
#include <map>
#include <set>

namespace retas::studio {
const char* stage_label(StageRole);
struct StageDisplay {
    std::optional<std::set<StageId>> included;
    std::set<StageId> folded, selection;
    StageId anchor{}, focused{};
};
struct StageLine {
    StageId id{};
    StageKind kind{};
    MotionTrack track;
    std::uint64_t media{};
    unsigned level{};
    std::string title;
    StageRole role{};
    bool audio{};
};
struct StageListing {
    std::uint64_t project{}, version{}, score{}, media{}, mix{};
    std::size_t timeline{};
    ScoreBank bank{};
    bool both{};
    std::uint64_t timing{}, roles{};
    TimelineStage tree;
    std::vector<StageLine> lines;
    std::map<MotionTrack, std::size_t> slots;
    std::map<StageId, std::vector<StageId>> siblings;
    std::map<StageId, std::size_t> rank;
    bool ordered{};
    std::vector<MediaClip> ordered_media;
    bool matches(std::uint64_t id, std::uint64_t epoch, std::uint64_t revision, std::uint64_t movies,
                 std::uint64_t preview, std::size_t page, ScoreBank current, bool all) const {
        return project == id && epoch == version && score == revision && media == movies && mix == preview &&
               timeline == page && bank == current && both == all;
    }
};
struct StageSelector {
    spiderui::Id browser{}, surface{};
    std::uint64_t serial{};
    std::size_t page{};
    spiderui::Rect anchor;
    TimelineStage tree;
    std::set<StageId> selection, defaults, folded;
    std::set<StageRole> folded_roles;
    bool roles{}, grouping{}, apply_camera{true};
    float left{}, right{};
};
struct StageEditor {
    std::uint64_t serial{};
    std::size_t page{};
    StageId target{};
    TimelineStage draft;
    std::size_t cursor{};
    StageAxis channel{StageAxis::PositionX};
    Interpolation mode{Interpolation::Bezier};
    bool recording{true}, expanded{true}, position_edit{true};
    std::optional<double> selected;
    std::map<unsigned, std::string> fields;
    std::string error;
    float scroll{};
    bool preview{};
    std::set<DrawingId> sources;
    std::map<DrawingId, std::pair<DrawingKey, spiderui::Picture>> images;
    std::optional<spiderui::Rect> box;
    struct Handle {
        enum Kind { Move, Scale, Rotate, Key, Left, Right, Cursor, Window, Pan } kind{};
        spiderui::Point start;
        spiderui::Rect area;
        double frame{}, value{}, scale{}, angle{}, width{}, height{}, distance{}, rotation{};
        double lo{}, span{};
        MotionKey key;
        ContinuousViewPoint point{}, center{};
        ScalarCurve initial;
    };
    std::optional<Handle> drag;
    std::vector<TimelineStage> history, redo;
    double view_zoom{1};
    spiderui::Point pan{};
};
}  // namespace retas::studio
