#pragma once
#include "project.hpp"
#include <set>

namespace retas::studio {
// Only saved documents with undo or redo steps survive closing a project.
// Reattach history if the reopened bytes still match the saved drawing.
class SessionHistory {
    struct SavedDrawing {
        std::shared_ptr<Document> document;
        std::shared_ptr<const Bytes> ink_source;
    };
    std::map<std::filesystem::path, SavedDrawing> documents_;
    struct SavedScore {
        Bytes source;
        ScoreDocument sheet;
    };
    std::map<std::filesystem::path, SavedScore> scores_;

public:
    void replace(Project& old, Project& incoming);
};
struct StoredView {
    std::uint64_t id{};
    DrawingId drawing{};
    ScoreBank bank{};
    std::size_t track{}, frame{}, left{}, top{};
    double zoom{1}, angle{};
    float x{}, y{};
    bool sheet{}, unbound{}, hidden{}, flip_x{}, flip_y{}, active{};
    bool operator==(const StoredView&) const = default;
};
struct PlaybackPreset {
    std::size_t first{},last{};
    std::vector<std::pair<ScoreBank,std::size_t>> tracks;
    bool loop{};
    bool operator==(const PlaybackPreset&) const = default;
};
using PlaybackSlots=std::array<std::optional<PlaybackPreset>,10>;
struct SessionView {
    ScoreBank bank{ScoreBank::Derived};
    std::size_t track{}, frame{};
    double zoom{1}, angle{};
    float x{}, y{};
    bool flip_x{}, flip_y{}, sheet{}, unbound{}, hidden{};
    Mode mode{Mode::Stylos};
    std::set<DrawingId> closed;
    std::vector<StoredView> windows;
    PlaybackSlots playback;
    bool operator==(const SessionView&) const = default;
    std::string tool, subtool;
};
struct RestoredSession {
    Project project;
    SessionView view;
    ColorProfile profile;
    DrawingId active{};
    std::string key;
    std::vector<RestoredSession> others;
    bool partial{};
    bool recovered{}, external_change{};
};
struct Checkpoint {
    std::vector<WrittenDrawing> drawings;
    std::optional<CutDelivery> package;
    std::optional<SavedLight> light;
    std::optional<MediaWrite> media;
    std::optional<WrittenSheet> sheet;
    bool recovered{}, published{};
    std::string error;
    // The UI uses the failed destination and the native error number to
    // distinguish a failed write-back from a failed local checkpoint.
    std::filesystem::path failed_path;
    std::error_code failed_code;

};
struct SessionMember {
    std::string key;
    const Project* project{};
    SessionView view;
};
struct GroupCheckpoint {
    std::vector<std::pair<std::string, Checkpoint>> members;
    std::string error;
    bool published{};
};
class SessionArchive {
public:
    static std::future<GroupCheckpoint> save_group(std::vector<SessionMember>,
                                                   const std::filesystem::path&,
                                                   bool write_named,
                                                   std::optional<bool> minimum,
                                                   bool discard);
    // Capture COW document snapshots on the editing thread. No history, UI
    // pointers, live Project or mutable backing escapes to the writer.
    static std::future<Checkpoint> save(const Project&,
                                        SessionView,
                                        const std::filesystem::path&,
                                        bool write_named,
                                        std::optional<bool> minimum_width = {},
                                        bool discard = false);
    static bool finish(Project&, Checkpoint&);
    static RestoredSession read(const std::filesystem::path&, OpenOptions = {});

private:
    static RestoredSession read_record(const std::filesystem::path&, OpenOptions, bool allow_group);
};
} // namespace retas::studio
