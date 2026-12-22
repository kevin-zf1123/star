#pragma once
#include "files.hpp"
#include <set>
#include <span>

namespace retas::studio {
struct RenameRules {
    enum class Mode { Replace, Add, Format };
    enum class Numbers { Keep, Offset, Replace, Sequence };
    Mode mode{};
    Numbers numbers{};
    bool before{}, first_run{};
    std::string match, text, start{"1"}, step{"1"}, digits, lower, upper;
    bool operator==(const RenameRules&) const = default;
};
struct RenamePreview {
    struct Row {
        ProjectFiles::Entry entry;
        fs::path name;
        std::string error;
        bool changed() const { return error.empty() && name != entry.name; }
    };
    std::vector<Row> rows;
    std::size_t changed{}, conflicts{}, protected_count{};
    std::string error;
    bool ready() const { return changed && !conflicts && error.empty(); }
    ProjectFiles::Change request(const fs::path& folder) const;
};
// Operate in the pane's displayed order, including when names sort numerically.
RenamePreview preview_rename(std::span<const ProjectFiles::Entry> directory, const std::set<fs::path>& selection,
                             const RenameRules& rules, bool external = false);

// Rules apply in delivery order. A manual name replaces only the stem of one
// result and keeps its place in the sequence, even when the filter changes.
struct ExportNames {
    RenameRules rules;
    std::map<fs::path, std::string> individual;
    bool empty() const { return individual.empty() && rules == RenameRules{}; }
    static std::string core_number(const fs::path&);
    RenamePreview preview(std::span<const fs::path>, NativePreferenceEncoding,
                          const std::set<fs::path>& core = {}) const;
    std::vector<fs::path> resolve(std::span<const fs::path>, NativePreferenceEncoding,
                                  const std::set<fs::path>& core = {}) const;
};
}  // namespace retas::studio
