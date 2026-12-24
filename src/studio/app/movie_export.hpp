#pragma once
#include "../media/movie_writer.hpp"
#include "../media/recording_codec.hpp"
#include "../media/image.hpp"
#include "frame_store.hpp"
#include <future>
#include <deque>

namespace retas::studio {
struct MoviePreferences {
    media::MovieFormat format{media::MovieFormat::Mp4};
    bool ask{true}, range{}, sound{}, underlay{}, folder{}, layers{}, lo{};
    bool show_shadow{true};
    bool timeline{};
    std::string base;
    fs::path directory;
    Bytes bookmark;
    media::MovieOutput output;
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
    std::atomic_size_t total{};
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
    TimelineStage stage;
    int paper_width{}, paper_height{};
    std::array<std::uint8_t, 3> paper{255, 255, 255};
    bool transparent_cache{};
    bool needs_alpha() const {
        return transparent_cache || !underlay.empty() || paper != std::array<std::uint8_t, 3>{255, 255, 255};
    }
    unsigned fps{};
    bool show_shadow{};
    media::MovieOutput output;
    std::string title;
    static MoviePlan capture(const Project&, std::span<const MotionTrack>, std::size_t first, std::size_t last,
                             const MoviePreferences&, std::shared_ptr<FrameStore>,
                             std::optional<MediaClip> native_audio, std::span<const ExposureStyle> styles = {},
                             const TimelineStage* preview = nullptr);
    fs::path write(const MovieTarget&, MovieStatus&, const fs::path& worker, unsigned threads) &&;
};
class MovieQueue {
    struct Job {
        std::shared_ptr<MovieStatus> info;
        std::unique_ptr<MoviePlan> plan;
        MovieTarget target;
        fs::path worker;
        unsigned threads{};
        std::future<media::RecordingExport> recording;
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
    std::shared_ptr<MovieStatus> submit_recording(std::future<media::RecordingExport>, MovieTarget, std::string title,
                                                  std::size_t count);
    std::shared_ptr<MovieStatus> poll();
    void clear_result() { last_.reset(); }
};
struct PlaybackLayers {
    std::vector<MotionTrack> tracks;
    std::vector<ExposureStyle> styles;
    std::vector<MotionTrack> visible_tracks() const {
        if (styles.empty())
            return tracks;
        std::vector<MotionTrack> list;
        for (std::size_t i = 0; i < tracks.size(); ++i)
            if (styles.at(i).opacity)
                list.push_back(tracks[i]);
        return list;
    }
    bool operator==(const PlaybackLayers&) const = default;
};
struct MovieDialog {
    bool visible{}, settings{}, from_playback{}, recording{}, custom_range{};
    std::array<std::string, 5> numbers{};
    float scroll{};
    MoviePreferences draft, initial;
    PlaybackLayers authored, playback;
    const PlaybackLayers& source() const { return draft.timeline ? playback : authored; }
    std::size_t first{}, last{};
    std::uint64_t serial{};
    std::string error;
};
}  // namespace retas::studio
