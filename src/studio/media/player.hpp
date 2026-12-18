#pragma once
#include "decoder.hpp"
#include <chrono>
#include <functional>
#include <map>

namespace retas::studio::media {
struct Transport {
    std::uint64_t serial{};
    std::size_t frame{};
    unsigned fps{};
    bool playing{}, loop{};
    std::size_t first{}, last{};
    std::chrono::steady_clock::time_point origin{};
    std::uint64_t prefetch_bytes{};
    bool operator==(const Transport&) const = default;
};
struct VideoFrames {
    std::uint64_t serial{}, revision{};
    std::size_t frame{};
    unsigned fps{};
    std::map<std::uint64_t, spiderui::Picture> pictures;
    std::string error;
};
// The UI only posts the latest playhead. Audio does not wait for video seeks
// or for a background drawing render. No native reader is shared by workers.
class Player {
    struct Impl;
    std::unique_ptr<Impl> impl_;

public:
    explicit Player(std::function<void()>);
    ~Player();
    void update(Transport, const MediaTimeline&,const std::optional<MediaClip>& sheet_audio={});
    std::shared_ptr<const VideoFrames> poll(std::string& audio_error);
};
} // namespace retas::studio::media
