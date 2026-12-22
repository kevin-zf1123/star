#include "decoder.hpp"
#include <array>
#include <stdexcept>

namespace retas::studio::media {
MediaInfo inspect(const std::filesystem::path& path) {
    auto decoder = open(path);
    auto info = decoder->info();
    if (info.video() && !decoder->video(0))
        throw std::runtime_error("media.decode");
    if (info.audio) {
        std::array<float, channels> samples;
        decoder->audio(0, samples);
    }
    return info;
}
}  // namespace retas::studio::media
