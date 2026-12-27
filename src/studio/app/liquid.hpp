#pragma once
#include "icons.hpp"
#include <spiderui/switch.hpp>
#include <spiderui/floating.hpp>
#include "pager.hpp"
#include <chrono>
#include <optional>

namespace retas::studio {
using Clock = std::chrono::steady_clock;
struct OrbContact {
    ui::Id view{}, widget{};
    ui::Point down{}, position{};
    ui::Point home{};
    OrbPlacement original;
    Clock::time_point since;
    bool resize{}, moved{};
    float initial_depth{};
    std::uint64_t sample_ns{};
    ui::Point release_velocity{};
    void sample(const ui::Event&);
};
enum class RingKind { Panel, Orb, Tool, Subtool, Add, Color, Clipboard, Timing, Presets, PinGroup };
struct OrbGroup {
    std::string tag;
    Glyph icon;
    std::string title;
    std::vector<Tool> tools;
    std::string label() const;
};
struct OrbTool {
    Tool tool;
    std::string slot;
    std::string title;
    std::size_t ordinal{};
    std::string key() const;
};
const OrbGroup& orb_group(Tool);
const OrbGroup& orb_group(std::string_view, Tool fallback);
std::vector<const OrbGroup*> orb_groups(const LiquidSettings&);
struct RingItem {
    Glyph glyph;
    std::string title;
    std::function<void()> action;
    bool selected{};
    std::optional<Tool> tool;
    std::optional<unsigned> color;
    std::vector<RingItem> choices;
    std::string slot;
    std::optional<unsigned> background;
};
struct Bubble {
    std::size_t index{};
    ui::Point center{};
    float radius{}, opacity{};
};
// Visual state only. Input and auto-scroll continue to use the fixed slots.
struct PickerLens {
    ui::Point point{}, from{}, target{};
    ui::Motion strength, travel;
    float gain{}, speed{};
    Clock::time_point last{};
    bool used{}, inside{}, moving{};
    void track(ui::Point, bool in_bounds, Clock::time_point, bool immediate);
    bool advance(Clock::time_point, bool immediate);
};
struct Ring {
    RingKind kind{};
    ui::Id view{};
    ui::Point center{}, origin{}, axis{}, inward{}, down{};
    PickerLens lens;
    float pitch{}, focus{}, progress{}, extent{}, nub_radius{};
    bool closing{}, pressed{}, slid{}, opened_on_hold{};
    Clock::time_point started{}, hover_since{}, step_due{}, shifted{};
    std::size_t first{};
    int edge{}, last_step{};
    float slide{};
    std::unique_ptr<Ring> child;
    std::size_t parent_index{};
    std::optional<std::size_t> next_child;
    float first_offset{};
    bool child_input{};
    std::function<void()> next;
    std::size_t visible{}, color_page{};
    float expansion{};
    void center_focus();
    std::vector<Bubble> bubbles(float open = 1, bool decorate = true) const;
    std::optional<std::size_t> hit(ui::Point, bool extend = false) const;
    ui::Rect damage() const;
    float radius{};
    std::vector<RingItem> items;
    std::optional<std::size_t> hovered;
};
struct CanvasPose {
    double zoom{1}, angle{};
    ui::Point pan{};
};
struct ContactView {
    CanvasPose before;
    ui::Point center{};
    bool changed{}, canvas{}, rapid{};
    std::size_t count{};
    Clock::time_point repeat{};
};
struct DropInput {
    ui::Point home{}, pressure{};
    float radius{}, fold{};
    unsigned priority{};
    bool rim{}, sizing{}, reduced{};
    friend bool operator==(const DropInput&, const DropInput&) = default;
};
struct DropPose {
    DropInput input{};
    Clock::time_point last{};
    ui::Point anchor{}, adhesion{}, velocity{};
    ui::Point pressure{}, squeeze{}, recoil{};
    // An orb's deflection from its current panel-adjusted home is transient.
    ui::Point deflection{}, return_speed{};
    float direction{}, turn{}, radius{};
    float submerged{}, sink_speed{};
    bool panel_tucked{};  // Hysteresis belongs to the animated pose, not the saved open flag.
    Clock::time_point stay_out{};
    ui::Contour contour;
    ui::Rect outer{};
    ui::Rect core() const {
        const auto cap = contour.circles.front();
        const auto d = cap.radius;
        return ui::Rect{cap.center.x - d, cap.center.y - d, 2 * d, 2 * d}.clipped(outer);
    }
    bool size_handle(ui::Point at) const {
        auto box = core();
        return submerged < .25f && contour.contains(at) && contour.depth(at) <= std::min(box.w, box.h) * .135f;
    }
    bool advance(Clock::time_point, ui::Rect safe, ui::Rect walls, const OrbPlacement&, bool immediate, float fold = 0);
    void reshape(ui::Point, ui::Rect safe);
};
struct DropBody {
    ui::Id id{};
    DropPose& pose;
    ui::Point home, previous, position;
    unsigned priority{};
    bool constrained{};
};
void separate_drops(std::span<DropBody>, ui::Rect safe);
float drop_reach(const DropPose&, ui::Point direction);
struct SwitchChoice {
    ui::Id id{};
    std::string name;
    std::function<void()> choose;
    std::optional<Glyph> icon;
    bool enabled{true};
    std::string tip;
};
struct SwitchTint {
    ui::Color accent, ink;
};
struct SwitchView {
    ui::Switch control;
    ui::Id widget{};
};
float picker_lift(float gap);
struct SatelliteMotion {
    PickerLens lens;
    float shift{}, from{}, target{};
    ui::Id capture{}, overlay{};
    std::string group;
    Clock::time_point released{}, advance{};
    std::size_t count{};
    std::optional<std::size_t> slot;
    int edge{};
    bool moving() const { return capture || released != Clock::time_point{} || lens.moving || lens.gain > 0; }
};
struct ModifierPad {
    struct Key {
        ui::Id view{};
        unsigned bit{};
    };
    // Native keyboard flags and held orb contacts have separate lifetimes.
    // Several fingers may own the same key, even on different pads.
    struct Press {
        ui::Id view{};
        unsigned mask{};  // Zero consumes the rest of a contact donated to a drag.
        ui::Point down{}, at{};
        bool dragging{};
        std::uint64_t sequence{};
    };
    struct Flight {
        ui::Id view{};
        unsigned bit{};
        ui::Point from{};
        Clock::time_point since{};
        std::uint64_t destination{};  // Zero returns to the original socket.
    };
    std::map<ui::Id, Key> controls;
    std::map<std::pair<ui::Device, std::uint64_t>, Press> contacts;
    std::vector<Flight> flights;
    ui::Id overlay{};
    std::uint64_t sequence{};
    unsigned held{};
    static constexpr unsigned space = 16;
#ifdef __APPLE__
    static constexpr unsigned primary = ui::Command;
#else
    static constexpr unsigned primary = ui::Control;
#endif
};
struct WorkspaceReveal {
    ui::Frame previous;
    Clock::time_point start{};
    float progress{};
};
struct LiquidUI {
    std::optional<WorkspaceReveal> reveal;
    float gesture_scroll{};
    ModifierPad modifiers;
    std::map<std::pair<ui::Id, ui::Id>, std::shared_ptr<SwitchView>> switches;
    std::map<ui::Id, SatelliteMotion> wheels;
    ui::FloatingLayout floating;
    ui::FloatingLayout windows;
    std::vector<ui::EdgePanel> strips;
    Clock::time_point window_tick{}, drop_tick{};
    ui::Id driver{};
    unsigned settled_frames{};
    ui::Id resizing{};
    std::map<ui::Id, ui::Id> panel_frames;
    std::map<ui::Id, ui::Point> displaced;
    std::map<ui::Id, ui::Rect> panel_homes;
    bool picking{}, pager_settings{};
    PagerState pages;
    std::optional<OrbContact> contact;
    std::optional<Ring> ring;
    std::optional<std::pair<ui::Id, Clock::time_point>> tap;
    std::map<ui::Id, DropPose> poses;
    struct Flight {
        ui::Point start, end, current;
        Clock::time_point launch;
        float seconds{};
    };
    std::map<ui::Id, Flight> flights;
    bool fold_edges{};
    ui::Id recalled{};
    std::optional<std::pair<ui::Device, std::uint64_t>> reveal_contact;
    bool tucked(ui::Id view) const {
        auto i = poses.find(view);
        return fold_edges && i != poses.end() && i->second.submerged >= .25f && view != recalled;
    }
    ui::Rect walls{};
    std::map<ui::Id, ui::Id> handles;
    std::map<ui::Id, ui::Id> arcs, arc_locks;
    std::optional<std::pair<ui::Id, unsigned>> adjusting;
    std::map<ui::Id, std::vector<ui::Id>> satellites;
    bool menu{}, settings{}, borderless{};
    ui::Rect safe{}, free{};
    bool order_tab{};
    std::string order_group;
    float order_scroll{};
    std::map<std::string, OrbTool> last_member;
    std::string unpinned_group;
    std::optional<Tool> last_brush;
    bool gesture_tab{}, pending_pencil{};
    std::size_t color_page{};
    std::optional<CanvasPose> before_fit;
    std::optional<ContactView> navigation;
    struct Swipe {
        struct Finger {
            ui::Point start, point;
        };
        std::map<std::uint64_t, Finger> fingers;
        bool rejected{}, claimed{}, switched{}, lifted{}, moved{};
        Clock::time_point since{};
    } swipe;
    std::optional<Clock::time_point> toast_until, layout_due;
    struct Completion {
        std::uint64_t serial{}, drawing{};
        std::size_t frame{}, track{};
        Clock::time_point until{};
        bool expanded{}, hovered{};
    } completion;
    bool suppress_touch_tap{};
    ui::Id active{}, long_press{};
    std::size_t choice{}, item{};
};
ui::Point orb_point(ui::Rect safe, const OrbPlacement&);
ui::Rect orb_bounds(ui::Rect safe, const OrbPlacement&);
std::vector<ui::Rect> satellite_bounds(ui::Rect safe, const OrbPlacement&, std::size_t count,
                                       std::optional<float> direction = {}, const StudioLayout* workspace = nullptr,
                                       const LiquidUI* live = nullptr, ui::Id owner = 0);
ui::DockEdge snap_edge(ui::Rect safe, ui::Point position);
ui::Rect orb_timeline_bounds(ui::Rect safe, const OrbPlacement&);
}  // namespace retas::studio
