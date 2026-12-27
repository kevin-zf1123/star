#pragma once
#include "packages.hpp"

namespace retas::studio::sdk {
enum class Replacement { UsePackage, KeepDisabled, Skip };
struct Change {
    std::optional<PluginInfo> local;
    std::optional<ImportItem> incoming;
    std::optional<std::vector<std::string>> tags, saved_tags;
    const std::vector<std::string>& labels() const;
    void restore_values(bool);
    PluginMode mode = PluginMode::SeparateProcess;
    bool enabled{}, removed{}, choose_version{}, restore_settings{}, use_local{}, skip{};
    const PluginInfo* plugin() const;
    bool editable() const;
    bool removable() const { return !removed && !skip && !use_local && (local || incoming); }
    bool changed() const;
    std::string operation() const;
};
struct Evaluation {
    std::map<std::string, std::string> issues;
    std::vector<PluginInfo> order;
};
struct Consent {
    std::string fingerprint;
    unsigned grants{};
    PluginMode mode = PluginMode::SeparateProcess;
    bool accepts(const PluginInfo&, PluginMode) const;
};
struct Profile {
    fs::path directory;
    std::map<std::string, Consent> enabled;
    std::string revision, issue;
    PluginPreferences settings;
    PluginTags tags;
    bool matches(const fs::path& folder, bool automatic) const {
        return directory.empty() ? automatic : folder == directory;
    }
};
Profile read_profile(const fs::path&);
std::string restore_enabled(Plugins&, const Profile&, bool automatic = false);
enum class SortColumn { Name, Version, State, Pending, Dependencies, Tags, Author };
struct LabelOrder {
    bool operator()(const std::string&, const std::string&) const;
};
using LabelSet = std::set<std::string, LabelOrder>;
struct Conditions {
    bool all{};
    LabelSet tags, authors;
    bool empty() const { return tags.empty() && authors.empty(); }
    bool matches(const Change&) const;
};
struct Filter {
    std::string search, dependency;
    Conditions include{true, {}, {}}, exclude{};
    bool pending_only{}, reverse{};
    bool active() const {
        return !search.empty() || !dependency.empty() || !include.empty() || !exclude.empty() || pending_only ||
               state != 0;
    }
    void clear() {
        auto old = sort;
        auto descending = reverse;
        *this = {};
        sort = old;
        reverse = descending;
    }
    int state{};
    SortColumn sort = SortColumn::Name;
};
struct Plan {
    std::map<std::string, Change> rows;
    Profile previous;
    std::map<std::string, Consent> approvals;
    fs::path directory;
    bool relative{}, relocating{};
    explicit Plan(const Plugins&, Profile, fs::path folder, bool relative = false);
    void add(ImportItem);
    void import_files(std::span<const fs::path>);
    void choose(const std::string&, Replacement);
    void toggle(const std::string&, bool);
    void remove(const std::string&);
    void cancel_change(const std::string&);
    bool changed() const;
    Evaluation evaluate() const;
    std::vector<std::string> list(const Filter&) const;
    std::vector<std::string> dependents(const std::string&, bool transitive) const;
    bool approved(const PluginInfo&) const;
    void approve(const PluginInfo&);
    // All existing settings and module activations survive a failed transaction.
    // An empty profile permits a session-only activation, without installation.
    void apply(Plugins&, PluginPreferences&, const fs::path& profile);
};
}  // namespace retas::studio::sdk
