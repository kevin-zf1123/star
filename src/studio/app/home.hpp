#pragma once
#include "../media/image.hpp"
#include "retas/studio/motion.hpp"
#include "track_appearance.hpp"
#include <chrono>
#include <future>

namespace retas::studio {
struct App;
class Project;
struct RecentDrawing {
    // The path identifies a member of an already opened project. It never
    // grants access to a file or refers to a ZIP extraction directory.
    std::string member, name, track;
    int bank{-1};
    std::size_t column{}, frame{};
    bool primary{}, unbound{};
    std::optional<std::size_t> draft;
    std::optional<std::size_t> timeline;
    bool both_banks{};
    bool operator==(const RecentDrawing&) const = default;
};
struct RestoredDrawing {
    ScoreBank bank{};
    std::size_t column{}, frame{};
    bool unbound{};
    std::optional<std::size_t> draft;
    bool both_banks{};
};
struct PlaybackSettings {
    std::size_t first{}, last{};
    bool loop{true}, visible{};
    MotionSelection::Mode mode{};
    std::set<MotionTrack> custom;
    bool operator==(const PlaybackSettings&) const = default;
};
struct RecentIdentity {
    std::uint64_t volume{}, file{}, created{};
    bool directory{};
    bool operator==(const RecentIdentity&) const = default;
    explicit operator bool() const { return file != 0; }
};
struct RecentProject {
    fs::path path;
    std::string name, detail;
    Bytes bookmark;
    spiderui::Picture image;
    unsigned frames{};
    std::optional<TrackMix> preview;
    std::optional<RecentDrawing> drawing;
    std::optional<PlaybackSettings> playback;
    RecentIdentity identity;
    bool attached{};
};
RecentIdentity recent_identity(const fs::path&);
media::Access locate_recent(const RecentProject&, const std::vector<fs::path>& nearby);
std::string studio_version();
struct HomeVersion {
    static constexpr spiderui::Id brand = 21001;
    using Time = std::chrono::steady_clock::time_point;
    bool hovered{}, pinned{}, dismissed{};
    float progress{};
    Time last{};
    bool visible() const { return pinned || (hovered && !dismissed); }
    void hover(bool over);
    void toggle();
    bool advance(Time now, bool reduced_motion);
};
struct Home {
    static constexpr spiderui::Id actions = 21017;
    bool visible{}, session{}, ready{}, dirty{}, read_error{};
    HomeVersion version;
    float scroll{}, action_scroll{};
    fs::path location, session_file;
    std::vector<RecentProject> recent;
    std::future<std::vector<RecentProject>> reading;
    std::future<void> writing;
    std::vector<media::Access> grants;
    std::future<media::Access> locating;
    fs::path requested, missing, relinking;
    void relocate(RecentProject&, const fs::path& to);
    void remember_drawing(const App&);
    std::optional<std::chrono::steady_clock::time_point> drawing_due;
    std::optional<RestoredDrawing> restore_drawing(Project&) const;
    void start(const fs::path& settings, const fs::path& session);
    bool poll();
    void remember(RecentProject);
    const TrackMix& preview(const fs::path&) const;
    void save_preview(const fs::path&, const TrackMix&);
    const PlaybackSettings* playback(const Project&) const;
    void save_playback(const Project&, const PlaybackSettings&);
    void remove(const fs::path&);
    void flush();
};
}  // namespace retas::studio
