#pragma once
#include <spiderui/ui.hpp>
#include <spiderui/motion.hpp>
#include <array>
#include <chrono>
#include <optional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace retas::studio {
enum class BarTarget { Main, Selection };
enum class BarKind { Action, Tool, Colors, Divider };
struct BarItem {
    BarKind kind{};
    std::string action;
    std::string subtool;
    std::vector<unsigned> colors;
    std::size_t active{};
    bool operator==(const BarItem&) const = default;
    static BarItem ink(unsigned rgb) { return {BarKind::Colors, {}, {}, {rgb}}; }
    static BarItem divider() { return {BarKind::Divider}; }
};
using BarItems = std::vector<BarItem>;
const BarItems& bar_defaults(BarTarget);
struct CommandBars {
    std::optional<BarItems> main, selection;
    bool show_selection{true};
    bool operator==(const CommandBars&) const = default;
    auto& custom(BarTarget t) { return t == BarTarget::Main ? main : selection; }
    const BarItems& get(BarTarget t) const {
        auto& items = t == BarTarget::Main ? main : selection;
        return items ? *items : bar_defaults(t);
    }
};
struct WorkspaceRead {
    bool bars{true}, units{true}, confirm{};
    bool operator==(const WorkspaceRead&) const = default;
};

struct BarInteraction {
    using Id = spiderui::Id;
    using Rect = spiderui::Rect;
    using P = spiderui::Point;
    using Time = std::chrono::steady_clock::time_point;
    static constexpr std::size_t none = std::size_t(-1);
    struct Cell {
        Id widget{};
        std::size_t index{none}, color{none};
    };
    struct Rail {
        BarTarget target{};
        Id host{};
        std::vector<Cell> cells;
        bool preview{}, group{};
        Id surface{}, view{}, track{}, back{}, forward{};
        bool vertical{}, fixed{};
        float offset{}, limit{}, step{spiderui::design::controls().tool};
    };
    struct Spot {
        BarTarget target{};
        std::size_t index{none}, color{none};
        bool group{};
        Rect highlight;
    };
    struct Drag {
        Id widget{}, surface{};
        BarTarget bar{};
        std::size_t index{none}, color{none};
        BarItem value;
        P down{}, at{};
        Time press{}, lifted{}, scrolled{};
        bool mobile{}, armed{}, moved{}, cancelled{};
        std::optional<Spot> destination;
        spiderui::Motion lift{spiderui::design::press};
    };
    struct Editor {
        BarTarget bar{};
        std::size_t category{}, selected{none};
        std::string search;
        float scroll{};
        std::optional<P> origin;
        P grab;
        bool dragging{}, focus_search{};
    };
    struct Group {
        BarTarget target{};
        std::size_t index{};
        Id anchor{};
        float scroll{};
    };
    struct Choice {
        BarItem value;
        std::string title;
        std::string section;
        std::size_t category{};
        bool enabled{true}, selected{};
    };
    struct Selection {
        Id root{};
        std::uint64_t owner{}, revision{};
        P offset{}, down{}, start{};
        bool dragging{};
    } launcher;
    struct Pan {
        Id host{}, surface{};
        std::uint64_t pointer{};
        P down{}, last{};
        bool column{}, moving{};
    };
    std::optional<Pan> pan;
    std::vector<Rail> rails;
    std::optional<Editor> editor;
    std::optional<Group> group;
    std::optional<Drag> drag;
    std::array<float, 4> offsets{};
    Id suppress{}, group_root{};
    Rect safe;
    std::vector<Choice> choices;
    std::vector<spiderui::MenuItem> menus;
    std::map<std::string, Choice, std::less<>> actions;
    bool indexed{};
};
}  // namespace retas::studio
