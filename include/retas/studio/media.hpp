#pragma once
#include "retas/archive.hpp"
#include "projection.hpp"
#include <optional>
#include <filesystem>
#include <memory>
#include <span>
#include <string_view>

namespace retas::studio {
struct MediaInfo {
    double seconds{};
    unsigned width{}, height{};
    bool audio{};
    bool video() const { return width && height; }
    bool operator==(const MediaInfo&) const = default;
};
enum class MediaView { Underlay, Subview };
struct MediaResource;
struct PlaybackFile {
    std::filesystem::path path;
    std::shared_ptr<void> access;
};
struct MediaClip {
    std::uint64_t id{};
    std::string name;
    std::filesystem::path file;
    MediaInfo info;
    // Timeline and trim points are zero-based in the project's timebase.
    // A missing sound offset follows the movie, including its trim.
    int start{}, trim{};
    std::optional<int> sound_start;
    bool embedded{}, visible{true}, muted{};
    double opacity{1};
    MediaView view{};
    // A zero width fits the drawing. Explicit placement uses paper pixels.
    double x{}, y{}, width{}, height{};
    double gain{1};  // Linear, unity on earlier manifests.
    // A visible clip remains on the sheet when muted. Imported sheet audio
    // takes over the built-in SXF sound, even after embedding or relinking.
    bool replaces_sheet_audio{};
    // Imported CSP tracks belong to one timeline. A missing index denotes
    // a project-wide reference, as in the original STAR media manifest.
    std::optional<std::size_t> timeline;
    double trim_fraction{}, duration{};  // Fraction of a source frame, then optional span in seconds.
    // Applied in document coordinates after fitting or explicit placement.
    Homography transform;
    Homography placement(double paper_width, double paper_height) const;
    // A copied clip keeps its extracted file alive for background decoders.
    std::shared_ptr<const MediaResource> resource;
    bool locked{};
    // Device-only locator. Never serialize this in a project or change
    // a CLIP's portable external link when resolving a document picker URL.
    std::shared_ptr<const PlaybackFile> local;
    const std::filesystem::path& playback_file() const { return local ? local->path : file; }
    void set_payload(std::string_view extension, std::span<const std::uint8_t>);
    std::optional<double> position(std::size_t frame, double fps, bool audio = false) const;
    std::optional<double> at(std::size_t frame, double fps, bool audio = false) const;
    bool operator==(const MediaClip&) const = default;
};
bool media_extension(const std::filesystem::path&);
struct MediaWrite {
    std::uint64_t revision{};
    std::filesystem::path file;
    std::vector<MediaClip> tracks;
    Bytes bytes;
    std::vector<std::filesystem::path> removed;
    std::vector<std::filesystem::path> sources;  // copy origins, aligned with tracks
};
class MediaTimeline {
    friend struct ProjectFiles;
    friend struct EditObservers;
    std::vector<MediaClip> tracks_, saved_, selected_;
    std::size_t page_{};
    std::uint64_t view_revision_{};
    void refresh();
    std::filesystem::path manifest_;
    Bytes original_;
    std::uint64_t generation_{}, acknowledged_{}, next_{1};
    std::string error_;
    bool incomplete_{};

public:
    static MediaTimeline read(const std::filesystem::path& sheet);
    static MediaTimeline imported(std::vector<MediaClip>, std::size_t page, bool incomplete = false);
    void select_timeline(std::size_t page);
    const auto& tracks() const { return selected_; }
    const auto& all_tracks() const { return tracks_; }
    auto revision() const { return view_revision_; }
    bool modified() const { return acknowledged_ != generation_; }
    const std::string& error() const { return error_; }
    bool incomplete() const { return incomplete_; }
    const MediaClip* find(std::uint64_t) const;
    std::uint64_t add(MediaClip);
    bool update(MediaClip);
    bool bind_local(const std::filesystem::path& source, std::shared_ptr<const PlaybackFile>);
    bool remove(std::uint64_t);
    // stage() runs on an immutable copy. Paths in its receipt point to
    // the installed working tree, never the publication staging folder.
    MediaWrite stage(const std::filesystem::path& directory, const std::filesystem::path& sheet, bool updating) const;
    MediaWrite save(const std::filesystem::path& sheet) const;
    MediaWrite clip_snapshot() const;
    void finish(MediaWrite);
    Bytes recovery() const;
    void restore(std::span<const std::uint8_t>, bool dirty = true);
};
}  // namespace retas::studio
