#pragma once
#include "retas/studio/media.hpp"
#include <spiderui/ui.hpp>
#include <memory>

namespace retas::studio::media {
constexpr int rate = 48000;
constexpr int channels = 2;
// One decoder belongs to one worker. Time is always the asset's presentation
// clock, including edits, preroll and the original timestamps of both streams.
class Decoder {
public:
    virtual ~Decoder() = default;
    virtual MediaInfo info() const = 0;
    virtual spiderui::Picture video(double seconds) = 0;
    // Read interleaved stereo at "rate". Gaps and the tail of the stream are silent.
    virtual void audio(std::int64_t first, std::span<float> out) = 0;
};
std::unique_ptr<Decoder> open(const std::filesystem::path&);
MediaInfo inspect(const std::filesystem::path&);
}  // namespace retas::studio::media
