#pragma once
#include "retas/studio/color.hpp"
#include "command_bar.hpp"
#include <spiderui/dock.hpp>
#include <array>
#include <map>
#include <set>
#include <optional>
#include <string>
#include <filesystem>
#include <tuple>

namespace retas::studio {
namespace ui = spiderui;
enum class Panel {
    Commands,
    Tools,
    Wheel,
    Channels,
    Palette,
    Recent,
    Subview,
    Properties,
    Navigator,
    Drawing,
    Exposure,
    Layers,
    Filmstrip,
    Timing,
    LightTable,
    Tasks,
    Assignments,
    Document,
    Chart,
    Batch,
    Subtools,
    Versions,
    ToolDetail,
    Extension,
    PressureIR
};
constexpr bool property_panel(Panel kind) {
    return kind == Panel::Properties || kind == Panel::ToolDetail;
}
struct PanelType {
    Panel kind;
    const char* key;
    const char* title_key;
    std::string title() const;
    ui::Point minimum;
};
std::span<const PanelType> panel_types(bool include_unavailable = false);
bool developer_panels();
const PanelType& panel_type(Panel);

// View settings belong to the workspace. Commands and document data stay on the app.
struct WorkFilter {
    std::size_t track{}, owner{}, state{}, assign{}, completion{};
    std::set<std::string> selected;
    std::map<std::string, std::pair<std::string, bool>> expected;
    std::string assignment_id, assignment_project;
    bool people{}, statistics{}, note_panel{}, keys_only{}, focus{};
    std::string note, note_source, current_id, anchor;
    std::size_t location{}, role{};
    bool note_editing{};
    std::string person, name, color;
};
enum class SubviewMode { Drawing, Sheet, Picture, Video };
struct PanelView {
    Panel kind{};
    std::string plugin_owner, plugin_panel;
    ColorModel model{ColorModel::HSV};
    bool compact{}, vertical{}, keep_in_focus{};
    float scroll{};
    double zoom{1};
    std::size_t page{}, shown{}, track_page{}, visible_tracks{};
    float track_label{60};
    std::size_t frame_span{};
    bool play_visible{};
    bool slider_left{}, all_ticks{};
    bool light_expanded{true}, light_slider{};
    std::array<bool, 2> light_folded{};
    std::array<float, 2> light_scroll{};
    std::array<std::uint64_t, 2> light_detail{};
    WorkFilter work;
    // An empty group follows the current subtool. A pinned panel can
    // show another box and receive drops without changing the active tool.
    std::string toolbox, shown_box, shelf_item, shelf_text, shelf_pending, shelf_seen;
    std::map<std::string, std::string> shelf_last;
    bool shelf_edit{}, shelf_remove{}, show_categories{};
    std::string detail_section, property_owner;
    bool object_types_open{}, object_actions_open{};
    float category_scroll{};
    unsigned dynamic_channel{}, dynamic_input{}, taper_target{};
    unsigned join_panel{}, join_axis{};
    std::optional<std::size_t> curve_node;
    std::uint64_t editing_group{}, group_document{};
    std::array<std::uint64_t, 3> check_anchor{};
    std::string group_name;
    float layer_tools_scroll{};
    std::set<std::uint64_t> folded_layers, folded_groups;
    std::string film_category;
    bool reverse_films{};
    std::set<std::string> folded_films;
    std::map<std::string, double> film_pages;
    std::map<std::string, double> film_offsets;
    bool manual_page{};
    std::optional<std::size_t> followed_frame;
    SubviewMode subview_mode{};
    bool pick_color{}, register_color{}, sync_view{};
    bool include_subfolders{true}, all_projects{}, independent_document{};
    std::uint64_t image_id{};
    std::size_t subview_index{};
    ui::Point pan{};
    double rotation{};
    bool mirror_x{}, mirror_y{};
};
enum class OrbRole { Panel, TrackPager, LightPager, ColorPick, Playback, Modifiers, Draft };
enum class PageReturn { Sequential, Direct, Stay };
struct OrbPlacement {
    bool operator==(const OrbPlacement&) const = default;
    ui::Point relative{.08f, .82f};
    float radius{34};
    ui::DockEdge edge{ui::DockEdge::Below};
    bool open{};
    std::string tool_group;  // Empty follows the selected tool. Otherwise this is a pinned group.
    ui::Point panel_size{};  // Width and height in points. Timelines and pagers store span and depth.
    OrbRole role{OrbRole::Panel};
    ui::Id attached{};
    bool pager_vertical{};
    bool pager() const { return role == OrbRole::TrackPager || role == OrbRole::LightPager; }
};
enum class TouchPolicy { PenOnly, Draw, Off };
enum class FingerTaps { UndoRedo, PreviousNext, Disabled };
enum class PencilTap { PenEraser, Cycle, Disabled };
enum class DraftAction { Switch, Layer, Track };
struct LiquidSettings {
    bool subtools{};
    TouchPolicy touch{TouchPolicy::PenOnly};
    FingerTaps taps{FingerTaps::UndoRedo};
    DraftAction draft{DraftAction::Switch};
    bool draft_swipe{true}, workspace_swipe{true};
    PencilTap pencil{PencilTap::PenEraser};
    bool rotate{true}, quick_fit{true}, clipboard{true}, rapid{}, reduce_motion{};
    PageReturn page_return{PageReturn::Sequential};
    std::array<std::string, 3> suffixes{"x,s,z", "xx,ss,zz", ""};
    bool show_background{}, single_stage{};
    std::vector<unsigned> favorites;
    std::vector<std::string> group_order;
    std::map<std::string, std::vector<std::string>> child_order;
    std::vector<std::string> tools{"PEN ", "ERAS"}, presets;
    auto groups() { return std::tie(subtools, group_order, child_order, tools, presets); }
    auto groups() const { return std::tie(subtools, group_order, child_order, tools, presets); }
};
struct StudioLayout {
    static constexpr float timing_height = .197f, timing_width = .24f;
    ui::DockLayout dock;
    std::map<ui::Id, PanelView> panels;
    // View zero is the permanent tab in the central canvas. Other views
    // belong either to this strip or to a regular dock stack.
    std::vector<ui::Id> main_tabs;
    ui::Id front_document{};
    bool in_main(ui::Id view) const;
    void remove_main_tab(ui::Id view);
    bool rulers{true}, tabs{true}, liquid{};
    CommandBars bars;
    std::optional<bool> metric;
    std::map<ui::Id, OrbPlacement> orbs;
    ui::Id standard_pager{};
    static constexpr ui::Point default_pager_size{274, 200};
    ui::Point compact_pager_size{default_pager_size};
    bool has_compact_orbs() const { return orbs.size() > (standard_pager ? 1u : 0u); }
    ui::Id orb(Panel, OrbPlacement, ui::Id copy = 0);
    void seed_orbs();
    static StudioLayout standard(bool vertical = false);
    ui::Id first(Panel) const;
    ui::Id make(Panel);
    ui::Id duplicate(ui::Id);
    void close(ui::Id);
    void move_timeline(bool vertical);
    void orient_timelines();
    bool pinned(ui::Id root) const;
    void pin(ui::Id root, bool enabled);
    ui::DockLayout focused() const;
    bool docked_side(ui::Id) const;
    ui::DockEdge edge(ui::Id leaf) const;
    ui::Id group(ui::Id leaf) const;
    void reset_pages();
    ui::Point minimum(ui::Id) const;
};
struct Layouts {
    std::optional<StudioLayout> session, base;
    std::map<std::string, StudioLayout> named;
    std::string selected;
    bool damaged{};
    bool automatic{true};
    WorkspaceRead read_options;
    std::optional<CommandBars> inherited_bars;
    std::optional<bool> inherited_unit;
    void capture(StudioLayout, bool force = false);
    static Layouts read(const std::filesystem::path&);
    void save(const std::filesystem::path&) const;
};
}  // namespace retas::studio
