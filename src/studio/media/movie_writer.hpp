#pragma once
#include "decoder.hpp"
#include "resample.hpp"
#include <functional>
#include <stop_token>
#include <string_view>

namespace retas::studio::media {
enum class MovieFormat { Mp4, Avi, Mkv, Gif, WebP, APng };
enum class Encoder { Automatic, Cpu, Hardware };
struct MovieOutput {
    unsigned width{}, height{}, kbps{};
    Encoder encoder{};
    ScaleFilter filter{ScaleFilter::Cubic};
    unsigned quality{90};
    bool lossless{};
    bool operator==(const MovieOutput&) const = default;
    bool original() const { return !width && !height && !kbps && encoder == Encoder::Automatic; }
};
inline bool animation(MovieFormat f) {
    return f >= MovieFormat::Gif;
}

std::string_view movie_extension(MovieFormat);
struct MovieSpec {
    int width{}, height{};
    unsigned fps{};
    std::size_t count{};
    // Return the stereo interval belonging to a zero-based output frame.
    // A single consumer pulls in sequence, independently of video back pressure.
    std::function<std::span<const float>(std::size_t)> audio;
    MovieOutput output;
};
// The export worker submits opaque RGBA frames. Audio is
// interleaved stereo at media::rate. The next call may reuse both buffers.
class MovieWriter {
public:
    virtual ~MovieWriter() = default;
    virtual void append(std::span<const std::uint8_t> rgba, bool hold) = 0;
    virtual void finish() = 0;
};
std::unique_ptr<MovieWriter> movie_writer(const std::filesystem::path&, MovieFormat, MovieSpec, std::stop_token);
#if defined(__APPLE__) || defined(_WIN32)
std::unique_ptr<MovieWriter> native_mp4(const std::filesystem::path&, MovieSpec, std::stop_token);
#endif
std::unique_ptr<MovieWriter> animated_image_writer(const std::filesystem::path&, MovieFormat, MovieSpec,
                                                   std::stop_token);
inline void poll_export(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("movie.cancelled");
}
inline void encoded(bool ok) {
    if (!ok)
        throw std::runtime_error("movie.encode_error");
}
}  // namespace retas::studio::media
