#pragma once
#include "input.hpp"
#include <memory>
#include <functional>

namespace retas::studio {
struct App;
enum class SettingsArea;
namespace config {
enum class Kind { All, Environment, Shortcuts, Modifiers, Tools, Extensions };
enum class Side { Unset, Left, Right };
enum class Origin { Menu, Preferences, Input, Session };
struct Version {
    std::filesystem::path path;
    Kind kind{};
    std::string title, created, details, error;
    std::filesystem::file_time_type modified{};
    std::uintmax_t size{};
};
struct Row {
    SettingsArea area;
    Kind kind;
    std::string section, title, left, right;
    bool different{}, available{true}, conflict{};
    Side selected{};
    std::array<std::vector<ui::Point>, 2> curves;
    bool group_binding{};
};
struct Conflict {
    std::string key, caption;
    std::vector<std::string> solutions;
    std::size_t solution{};
};
struct Comparison;
struct Manager {
    Origin origin{Origin::Menu};
    Kind kind{Kind::All};
    std::filesystem::path folder;
    std::vector<Version> versions;
    std::optional<std::size_t> selected;
    std::string title, notice, query, filter, caption;
    bool deleting{}, differences{true};
    float scroll{};
    std::optional<std::size_t> detail;
    std::chrono::steady_clock::time_point last_click{};
    ui::Device last_device{};
    ui::Point last_point{};
    std::shared_ptr<Comparison> comparison;
    std::vector<Row> rows;
    std::vector<Conflict> conflicts;
    std::size_t conflict{}, picked{};
    void refresh(std::filesystem::path select = {});
    void capture(App&);
    void import_file(App&, const std::filesystem::path&);
    void export_file(const std::filesystem::path&) const;
    void rename_selected();
    void delete_selected();
    void preview(App&);
    void choose(Side, std::optional<std::size_t> row = {});
    void resolve(std::size_t solution);
    void apply(App&);
    void back();
    void panel(App&, ui::Rect);
    bool session() const { return origin == Origin::Session; }
    bool ready() const;
    std::vector<std::size_t> visible() const;

private:
    void update_conflicts();
};
std::string kind_title(Kind);
std::string area_title(SettingsArea);
std::string command_title(const InputProfile&, const Binding&);
std::string command_section(const Binding&);
std::string rule_title(const InputProfile&, const ModifierRule&);
std::string rule_effect(const InputProfile&, const ModifierRule&);
enum : ui::Id {
    Panel = ui::Id{1} << 35,
    Close,
    Location,
    Filter,
    Title,
    Capture,
    Import,
    Export,
    Rename,
    Remove,
    Preview,
    List,
    Notice,
    ConfirmDelete,
    CancelDelete,
    Query,
    Find,
    Differences,
    Left,
    Right,
    Clear,
    Apply,
    Back,
    ConflictChoice,
    ConflictNext,
    ConflictText,
    Body,
    Status,
    Open,
    Manage,
    Detail,
    DetailClose,
    DetailBody,
    RowStart = ui::Id{1} << 36
};
}  // namespace config
}  // namespace retas::studio
