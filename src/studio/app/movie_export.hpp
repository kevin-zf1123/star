#pragma once
#include "../media/movie_writer.hpp"
#include "../media/image.hpp"
#include "frame_store.hpp"
#include <future>
#include <deque>

namespace retas::studio {
struct MoviePreferences {
    media::MovieFormat format{media::MovieFormat::Mp4};
    bool ask{true}, range{}, sound{}, underlay{}, folder{}, layers{}, lo{};
    bool show_shadow{true};
    std::string base;
    fs::path directory;
    Bytes bookmark;
    bool operator==(const MoviePreferences&) const = default;
};
struct MovieTarget {
    fs::path file;
    bool number{true};
    std::shared_ptr<void> access;
};
std::string movie_basename(const Project&, std::span<const MotionTrack>, const MoviePreferences&);
fs::path default_movie_folder(const Project&);
struct MovieStatus {
    enum class State { Pending, Running, Stopping, Publishing, Complete, Cancelled, Failed };
    std::atomic<State> state{State::Pending};
    std::stop_source cancel;
    std::atomic_size_t frames{}, reused{};
    std::size_t total{};
    fs::path file;
    std::string title, error;
    bool stop();
};
struct MoviePlan {
    MotionPlan artwork;
    std::vector<FrameToken> keys;
    std::shared_ptr<FrameStore> cache;
    std::shared_ptr<StarPackage> package;
    std::vector<MediaClip> sound, underlay;
    unsigned fps{};
    bool show_shadow{};
    std::string title;
    static MoviePlan capture(const Project&,
                             std::span<const MotionTrack>,
                             std::size_t first,
                             std::size_t last,
                             const MoviePreferences&,
                             std::shared_ptr<FrameStore>,
                             std::optional<MediaClip> native_audio);
    fs::path write(const MovieTarget&, MovieStatus&, const fs::path& worker, unsigned threads) &&;
};
class MovieQueue {
    struct Job {
        std::shared_ptr<MovieStatus> info;
        std::unique_ptr<MoviePlan> plan;
        MovieTarget target;
        fs::path worker;
        unsigned threads{};
    };
    std::deque<Job> jobs_;
    std::future<fs::path> writer_;
    std::shared_ptr<MovieStatus> last_;
    void start();

public:
    ~MovieQueue();
    bool busy() const { return !jobs_.empty(); }
    std::size_t size() const { return jobs_.size(); }
    std::shared_ptr<MovieStatus> status() const { return jobs_.empty() ? last_ : jobs_.front().info; }
    auto jobs() const {
        std::vector<std::shared_ptr<MovieStatus>> list;
        for (auto& entry : jobs_)
            list.push_back(entry.info);
        return list;
    }
    std::shared_ptr<MovieStatus> submit(MoviePlan, MovieTarget, fs::path worker, unsigned threads);
    std::shared_ptr<MovieStatus> poll();
    void clear_result() { last_.reset(); }
};
struct MovieDialog {
    bool visible{}, settings{}, from_playback{};
    MoviePreferences draft, initial;
    std::vector<MotionTrack> tracks;
    std::size_t first{}, last{};
    std::uint64_t serial{};
    std::string error;
};
} // namespace retas::studio
