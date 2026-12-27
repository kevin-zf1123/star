#pragma once
#include <spiderui/ui.hpp>

namespace retas::studio::chrome {
namespace ds = spiderui::design;
#ifdef RETAS_MOBILE
inline constexpr auto density = ds::Density::Touch;
inline constexpr spiderui::Point minimum{300, 300};
#else
inline constexpr auto density = ds::Density::Regular;
inline constexpr spiderui::Point minimum{480, 360};
#endif
inline constexpr auto controls = ds::controls(density);
inline constexpr auto dense = ds::controls(ds::Density::Compact);
inline constexpr auto regular = ds::controls();
inline constexpr auto touch = ds::controls(ds::Density::Touch);

// These thresholds budget space for the actual panels around the drawing.
// They apply to the displayed dock and never change a user's saved split.
struct Workspace {
    float wheel{1100}, subview{928}, layers{730}, film_height{535}, timing_height{430};
    float full_status{940}, cache_status{650}, memory_status{465}, mini_status{318};
    float status_height{regular.row - ds::space.hairline};
    float title_height{regular.button}, switch_width{52}, safe_inset{ds::space.inset};
    std::chrono::milliseconds dock_dwell{220};
};
inline constexpr Workspace workspace{};
struct CommandRail {
    float divider{ds::space.gutter}, padding{ds::space.tight}, cap{ds::space.small / 2};
    float step_min{density == ds::Density::Touch ? touch.tool : regular.row};
    float step_max{controls.tool}, height{controls.toolbar};
    float arrow{density == ds::Density::Touch ? touch.button : 22};
    float editor{controls.tool + cap};
    std::chrono::milliseconds arm_palette{300}, arm_reorder{400};
    float edge_scroll{ds::space.gutter};
    constexpr float length(std::size_t buttons, std::size_t dividers, float step) const {
        return padding * 2 + dividers * divider + buttons * step;
    }
};
inline constexpr CommandRail commands{};
struct Gallery {
    float tile{112}, caption{ds::type.caption.line}, indent{ds::space.inset};
    float gap{ds::space.small}, side_threshold{364}, max_sidebar{210};
    float album_row{controls.row};
};
inline constexpr Gallery gallery{};
struct Orb {
    std::chrono::milliseconds hold{460}, double_tap{275};
    float minimum_radius{touch.button / 2};
    float falloff{1.65f}, row_lift{.26f}, satellite_lift{.23f};
    constexpr spiderui::Color rim(spiderui::Theme theme) const {
        return spiderui::Color::rgb(theme == spiderui::Theme::Light ? 0xffffff : 0xa5b8d7, .56f);
    }
};
inline constexpr Orb orb{};
}  // namespace retas::studio::chrome
