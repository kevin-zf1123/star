#pragma once
#include "../media/image.hpp"
#include "track_appearance.hpp"
#include <chrono>
#include <future>

namespace retas::studio {
struct App;
class Project;
struct RecentDrawing {
    // The path identifies a member of an already opened project. It never
    // grants access to a file or refers to a ZIP extraction directory.
    std::string member,name,track;
    int bank{-1};
    std::size_t column{},frame{};
    bool primary{},unbound{};
    std::optional<std::size_t> draft;
    bool operator==(const RecentDrawing&)const=default;
};
struct RestoredDrawing {
    ScoreBank bank{};
    std::size_t column{},frame{};
    bool unbound{};
    std::optional<std::size_t> draft;
};
struct RecentProject {
    fs::path path;
    std::string name, detail;
    Bytes bookmark;
    spiderui::Picture image;
    unsigned frames{};
    std::optional<TrackMix> preview;
    std::optional<RecentDrawing> drawing;
};
struct Home {
    bool visible{}, session{}, ready{}, dirty{}, read_error{};
    float scroll{};
    fs::path location, session_file;
    std::vector<RecentProject> recent;
    std::future<std::vector<RecentProject>> reading;
    std::future<void> writing;
    std::vector<media::Access> grants;
    void remember_drawing(const App&);
    std::optional<std::chrono::steady_clock::time_point> drawing_due;
    std::optional<RestoredDrawing> restore_drawing(Project&) const;
    void start(const fs::path& settings, const fs::path& session);
    bool poll();
    void remember(RecentProject);
    const TrackMix& preview(const fs::path&) const;
    void save_preview(const fs::path&, const TrackMix&);
    void remove(const fs::path&);
    void flush();
};
} // namespace retas::studio
