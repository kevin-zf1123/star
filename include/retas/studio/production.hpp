#pragma once
#include "exposure.hpp"
#include <memory>
#include <span>
#include <map>
#include <set>

namespace retas::studio {
struct Person {
    std::string id, name, color;
};
enum class DrawingRole { Unclassified, Key, Inbetween };
struct Assignment {
    std::string id, label;
    std::optional<std::string> assignee;
    bool complete{}, locked{};
    std::string origin, native_label;
    bool ambiguous{};
};
struct AssignmentGrid {
    std::vector<Assignment> drawings;
    std::vector<std::vector<std::size_t>> cells;
    const Assignment* at(std::size_t track, std::size_t frame) const {
        if (track >= cells.size() || frame >= cells[track].size())
            return nullptr;
        const auto n = cells[track][frame];
        return n ? &drawings.at(n - 1) : nullptr;
    }
};
struct DrawingTask {
    std::size_t track{}, first{}, uses{};
    std::string name;
    Assignment drawing;
    bool matched{};
    DrawingRole role{};
    std::vector<std::size_t> starts;
    std::set<std::string> sources;
    bool redraw{};
};
// Source lists hold paths to image files or directories. The number used
// to search them belongs to the drawing, not to the source path.
struct OriginalSource {
    std::string number, manual, folder;
    std::optional<std::vector<std::string>> sources;
    bool conflict{};
};
struct WorkTotals {
    std::size_t keys{}, between{}, unknown{}, redraw{}, finished{}, unassigned{};
    std::size_t total() const { return keys + between + unknown; }
    void add(const DrawingTask&);
};
struct WorkBreakdown {
    std::string track;
    WorkTotals totals;
    std::map<std::string, std::vector<std::string>> assignments;
};
struct WorkReport {
    WorkTotals totals;
    std::vector<WorkBreakdown> tracks;
    static WorkReport make(std::span<const DrawingTask>);
    static std::string ranges(std::span<const std::string>);
};
struct TransferHints {
    std::map<std::string, std::string> fixed;
    std::map<std::size_t, std::string> fixed_at;
    std::set<std::string> split;
    std::set<std::size_t> manual;
    std::optional<std::size_t> tail;
    bool mouth{};
};
struct TaskChange {
    // No value preserves a field. An empty assignee removes the assignment.
    std::optional<std::string> assignee;
    std::optional<bool> complete;
};
struct WorkEdits {
    std::set<std::string> drawings;
    // Absence preserves this property. An empty person ID removes an assignment.
    std::optional<std::string> assignee;
    std::optional<bool> complete;
    std::optional<Person> person;
    std::optional<std::string> note;
    std::map<std::size_t, bool> mouth_layers;
    // For the first edit in a native project without an ATS. IDs are
    // assigned by the worker once, after it captures the source timing.
    std::set<std::pair<std::size_t, std::size_t>> new_sheet_cells;
    std::optional<std::string> remove_person;
    std::map<std::string, TaskChange> changes;
    std::optional<std::string> initial_project_id;
};
// ATS data is an immutable source template. Exposure edits always occur in
// ScoreDocument. Assignment copies address the original IDs, never the path.
class Production {
    struct Data;
    std::shared_ptr<const Data> data_;
    explicit Production(std::shared_ptr<const Data>);

public:
    struct TrackName {
        std::string name, native, folder;
        bool operator==(const TrackName&) const = default;
    };
    using TrackNames = std::vector<TrackName>;
    TrackNames track_names() const;
    Production with_tracks(const TrackNames& before, const TrackNames& after) const;
    Production merge_tracks(const Production& before, const Production& after) const;
    static Production read(std::span<const std::uint8_t>);
    static std::string new_id();
    static Production from_sheet(const ScoreData&, NativePreferenceEncoding, std::string name);
    AssignmentGrid progress(const ScoreData&, NativePreferenceEncoding) const;
    std::vector<DrawingTask> tasks(const ScoreData&, NativePreferenceEncoding) const;
    std::string project_id() const;
    std::string note() const;
    std::string author() const;
    std::string native_track(std::size_t) const;
    std::string catalog_track(std::size_t, std::string_view displayed) const;
    OriginalSource original_source(std::size_t, std::string_view drawing_id, std::string_view original_number) const;
    std::string original_folder(std::size_t) const;
    std::vector<std::string> original_numbers(std::size_t, std::string_view drawing_id) const;
    void check_native_write(const ScoreData&, NativePreferenceEncoding) const;
    bool ambiguous() const;
    TransferHints transfer_hints(std::size_t track) const;
    Bytes apply(const WorkEdits&) const;
    const Bytes& original() const;
    bool same_source(const Production& other) const { return data_ == other.data_; }
    std::span<const Person> people() const;
    ScoreDocument make_sheet(NativePreferenceEncoding) const;
    bool fits(const ScoreData&, NativePreferenceEncoding) const;
    std::optional<Assignment> assignment(const ScoreData&, NativePreferenceEncoding, std::size_t track,
                                         std::size_t frame) const;
    Bytes edited(std::string_view drawing, const std::optional<std::string>& assignee, bool complete) const;
};
}  // namespace retas::studio
