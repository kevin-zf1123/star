#pragma once
#include "app.hpp"
#include "config_values.hpp"

namespace retas::studio::config {
struct Values {
    Json preferences;
    InputProfile keys;
    StrokeOptions tools;
    ui::Picture wallpaper;
    std::string image_name;
    std::map<std::string, bool> extensions;
    std::map<std::string, Json> brushes;
    // Older tool backups contained only routes and scalar brush parameters.
    bool complete_groups{true};
    std::set<std::string> removed_slots;
    std::map<std::uint64_t, ColorProfile> colors;
    std::map<std::uint64_t, PlaybackSettings> playback;
    std::optional<App::TimingView> timeline;
    std::map<std::string, std::map<std::string, Json>> tool_edits;
    std::optional<DrawingId> plate;
};
struct Target {
    bool tool{};
    std::string name, scope, subtool;
    auto operator<=>(const Target&) const = default;
    bool matches(const Binding& b) const { return name == b.name && scope == b.scope && subtool == b.subtool; }
    std::string title(const InputProfile&) const;
};
struct Chord {
    unsigned key{}, mods{};
    std::string scope;
    auto operator<=>(const Chord&) const = default;
};
struct Resolution {
    Chord chord;
    std::vector<Target> owners;
    bool cycle{}, live{}, saved{};
};
struct Change {
    std::function<void(Values&, const Values&)> take;
    std::optional<Target> target;
    std::string slot;
    struct Field {
        std::string path;
        Json left, right;
    };
    std::optional<Field> field;
};
struct Comparison {
    Values left, right, saved;
    std::vector<Change> changes;
    std::vector<Resolution> problems;
    std::map<std::string, std::size_t> decisions;
    std::vector<Row> rows;
    void add(Row row, Change change) {
        rows.push_back(std::move(row));
        changes.push_back(std::move(change));
    }
    void preferences(const App&, bool separate_groups = false);
    void tool_groups();
    void tool_preferences();
    void input(Kind);
    void extensions(App&);
    void brush_options();
    void project_options(App&);
    void build(Manager&, App&, Kind);
    void stage(Manager&);
    void project(const Manager&, Values& live, Values& persisted) const;
    void commit(Manager&, App&);
};
Values capture_values(App&, Origin);
Values persistent_values(App&, const Values&);
void read_version(Values&, Version&, const fs::path&, Bytes* verified = nullptr);
void create_version(const fs::path&, const Values&, Kind);
void capture_brushes(Values&);
void check_materials(const InputProfile&);
void merge_brushes(Values&, const Values& previous);
void store_brushes(App&, const InputProfile& next, const InputProfile& previous);
void validate_keys(Values&);
void order_slots(InputProfile&, const InputProfile&);
void commit_tool_draft(App&, const InputProfile&, const StrokeOptions&, bool persist);
inline constexpr std::array group_fields{"subtools", "groupOrder", "childOrder", "tools", "presets"};
inline constexpr std::array tool_preference_fields{"lineSelection", "slideFill", "normalizeSutMultiply"};
void store_colors(App&, const Values& live, const Values& disk, const Values& saved);
Version describe_version(const fs::path&);
std::string default_title(Kind);
void import_legacy(Values&, Version&, const fs::path&, std::span<const std::uint8_t>);
}  // namespace retas::studio::config
