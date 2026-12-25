#pragma once
#include "workspace.hpp"
#include "retas/studio/project.hpp"
#include "retas/studio/motion.hpp"
#include <chrono>
#include <optional>

namespace retas::studio {
FilmStage film_stage(const Drawing&, const LiquidSettings&);
std::string stage_title(FilmStage);
unsigned stage_color(FilmStage);
struct FilmOption {
    FilmStage stage{FilmStage::Animation};
    DrawingId image{};
    std::string version;
    bool main{};
};
using PagerFolders = std::map<MotionTrack, std::string>;
struct PagerPage {
    DrawingId id{};
    std::optional<Placement> place;
    bool reference{}, blank{};
    DrawingId owner{};
    std::optional<FilmOption> choice;
    bool apply_choice{};
    std::shared_ptr<const PagerFolders> folders;
    std::shared_ptr<const std::map<MotionTrack, StageLook>> restore_eyes;
    std::optional<Placement> scope;
    std::optional<MotionTrack> restore_opened;
    bool select_group{};
    std::uint32_t registration{};
};
struct PagerLane {
    FilmStage stage{};
    std::string track;
    std::vector<PagerPage> frames;
    std::optional<MotionTrack> column;
    std::string group;
};
struct PageDrag {
    ui::Id view{};
    std::uint64_t serial{};
    std::shared_ptr<const std::vector<PagerLane>> lanes;
    // One destination for every stage at the frame where the swipe began.
    struct Target {
        std::size_t index{};
        PagerPage page;
    };
    std::vector<std::optional<Target>> targets;
    PagerPage origin;
    std::vector<FilmOption> levels;
    std::size_t level{}, first_level{};
    bool single{};
    float offset{}, across{};
    std::size_t row{}, index{}, start_row{}, start_index{};
    ui::Point press{};
    std::chrono::steady_clock::time_point began;
    enum Axis { Pending, Page, Lane, Move, Resize, Control } axis{};
    enum Button { None, Rotate, Close, Previous, Next, Through, Single, Extra } button{};
    bool drew{}, finish{};
    bool return_on_release{};
    bool keep_page{};
    int pressed_slot{};
    ui::Rect initial_box, moving_box;
    DrawingId dragged{};
    bool vertical{};
};
struct PagerKey {
    std::uint64_t serial{}, sheet{}, registrations{}, versions{}, display{};
    std::size_t count{};
    std::string track;
    std::array<std::string, 3> suffixes;
    std::optional<std::size_t> column;
    std::optional<ScoreBank> source_bank;
    std::uint64_t page{}, structure{}, view{};
    std::size_t frame{};
    bool operator==(const PagerKey&) const = default;
};
struct PagerMotion {
    float along{}, across{};
    std::chrono::steady_clock::time_point start{};
    std::chrono::microseconds duration{};
    std::vector<std::optional<PageDrag::Target>> targets;
    float remaining(std::chrono::steady_clock::time_point) const;
};
struct PagerState {
    std::optional<PageDrag> drag;
    std::vector<PagerPage> back;
    std::map<ui::Id, PagerMotion> slides;
    // Tapping the selected mode overrides only this flipper. The configured
    // slow-drag behavior remains the default for other and newly opened ones.
    std::set<ui::Id> reverse_return;
    PageReturn return_mode(ui::Id view, PageReturn preference) const {
        if (!reverse_return.contains(view))
            return preference;
        return preference == PageReturn::Stay ? PageReturn::Sequential : PageReturn::Stay;
    }
    ui::Id returning{};
    float return_step{};
    std::optional<Placement> sheet_anchor;
    std::chrono::steady_clock::time_point next;
    std::uint64_t serial{};
    DrawingId owner{};
    std::map<ui::Id, ui::Id> handles;
    std::vector<PagerPage> light_pages;
    std::array<std::string, 3> suffix_fields;
    std::shared_ptr<const std::vector<PagerLane>> tracks;
    PagerKey tracks_key;
    std::size_t selected_track{};
    std::optional<PagerPage> track_draft;
    DrawingId background_draft{};
    bool show_background_draft{};
    DrawingId background{};
    PageReturn policy{};
    std::string notice;
    std::string original_track;
    DrawingId track_anchor{};
    std::optional<PagerPage> alternate;
    std::optional<PagerPage> pending;
    ui::Id snap_target{};
};
}  // namespace retas::studio
