#pragma once
#include "media/clip_source.hpp"
#include <span>

namespace retas::studio::media::clip_detail {
struct MediaTrack {
    Id layer;
    Extent mixer;
    bool audio;
    std::size_t page;
    Id id{};
};
void read_media(ReaderState&, ImportedAnimation&, std::span<const MediaTrack>);
}  // namespace retas::studio::media::clip_detail
