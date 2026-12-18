#pragma once
#include "retas/archive.hpp"
#include <optional>
#include <filesystem>
#include <span>

namespace retas::studio {
struct MediaInfo {
    double seconds{};
    unsigned width{}, height{};
    bool audio{};
    bool video() const { return width && height; }
    bool operator==(const MediaInfo&) const = default;
};
enum class MediaView { Underlay, Subview };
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
    double gain{1}; // Linear, unity on earlier manifests.
    // A visible clip remains on the sheet when muted. Imported sheet audio
    // takes over the built-in SXF sound, even after embedding or relinking.
    bool replaces_sheet_audio{};
    std::optional<double> position(std::size_t frame,unsigned fps,bool audio=false) const;
    std::optional<double> at(std::size_t frame, unsigned fps, bool audio = false) const;
    bool operator==(const MediaClip&) const = default;
};
bool media_extension(const std::filesystem::path&);
struct MediaWrite {
    std::uint64_t revision{};
    std::filesystem::path file;
    std::vector<MediaClip> tracks;
    Bytes bytes;
    std::vector<std::filesystem::path> removed;
    std::vector<std::filesystem::path> sources; // copy origins, aligned with tracks
};
class MediaTimeline {
    std::vector<MediaClip> tracks_, saved_;
    std::filesystem::path manifest_;
    Bytes original_;
    std::uint64_t generation_{}, acknowledged_{}, next_{1};
    std::string error_;

public:
    static MediaTimeline read(const std::filesystem::path& sheet);
    const auto& tracks() const { return tracks_; }
    auto revision() const { return generation_; }
    bool modified() const { return acknowledged_ != generation_; }
    const std::string& error() const { return error_; }
    const MediaClip* find(std::uint64_t) const;
    std::uint64_t add(MediaClip);
    bool update(MediaClip);
    bool remove(std::uint64_t);
    // stage() runs on an immutable copy. Paths in its receipt point to
    // the installed working tree, never the publication staging folder.
    MediaWrite
    stage(const std::filesystem::path& directory, const std::filesystem::path& sheet, bool updating) const;
    MediaWrite save(const std::filesystem::path& sheet) const;
    void finish(MediaWrite);
    Bytes recovery() const;
    void restore(std::span<const std::uint8_t>);
};
} // namespace retas::studio
