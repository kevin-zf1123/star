#pragma once
#ifndef RETAS_MOBILE
#include "app.hpp"
#include "../plugins/installation.hpp"

namespace retas::studio {
struct App::ExtensionManager {
    enum class Page { List, Filters, Details, Tags, Backups, Folder, Discard };
    Page page = Page::List;
    sdk::Plan plan;
    sdk::Filter filter, editing;
    std::string selected, notice, tag_text;
    std::optional<std::vector<std::string>> editing_tags;
    std::set<std::string> marked;
    std::vector<ui::PickedPhoto> drops;
    std::future<sdk::Plan> reading;
    std::future<void> writing;
    bool review{}, path_changed{}, checking{}, suspended{}, reveal{}, focus_tag{};
    float review_scroll{}, scroll{}, details_scroll{}, horizontal{}, actions_scroll{}, row_height{29};
    std::array<float, 7> column_widths{};
    float separator_start{}, separator_width{};
    std::array<float, 4> filter_scroll{};
    std::vector<std::string> visible;
    std::string last_details, last_review, first_visible;
    float first_offset{};
    std::optional<size_t> mark_anchor;
    ui::Id twice{};
    explicit ExtensionManager(App&);
    bool busy() const { return reading.valid() || writing.valid(); }
    bool pending() const { return plan.changed() || path_changed; }
    bool listing() const { return page == Page::List && !review; }
    void select(const std::string&);
    void dismiss(App&);
    bool key(App&, const ui::Event&);
    void stage(const std::vector<ui::PickedPhoto>&);
    void visible_scroll(App&);
    void toggle(App&, bool);
    void remove(App&);
    void details(App&, const std::string&);
    void tag_page(App&);
    void verify(App&);
    void family(App&, const std::string&);
    void permissions(App&);
    void table(App&, ui::Rect, const sdk::Evaluation&);
    void row_menu(App&, ui::Id, ui::Point, const std::string&);
    void detail_panel(App&, ui::Rect);
    void filter_panel(App&, ui::Rect);
    void tag_panel(App&, ui::Rect);
};
}  // namespace retas::studio
#endif
