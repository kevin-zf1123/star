#pragma once
#include "media/clip_tiles.hpp"
#include <string>
#include <vector>

namespace retas::studio::media::clip_detail {
Bytes external_path(const fs::path&);
Bytes image_placement(const Homography&, unsigned width, unsigned height);
// A source can be reused by several segments, including different pages.
// Each segment has its own layer UUID and mixer, but the payload is shared.
struct MediaWriter {
    struct Source {
        const MediaClip* clip;
        std::string uuid;
    };
    struct Segment {
        std::size_t source;
        std::string object;
    };
    const ImportedAnimation& book_;
    std::vector<Source> sources_;
    std::vector<Segment> segments_;

    explicit MediaWriter(const ImportedAnimation&);
    void bank(ClipStore&) const;
    Id add_source(ClipStore&, std::size_t index) const;
    void layer(ClipStore&, ClipTiles&, std::size_t index, int layer, int next, const Bytes& uuid, int mipmap,
               const BaseInfo& paper, Id object = 0) const;
    void track(ClipStore&, std::size_t index, const Bytes& uuid, int id, int next, Id bank = 2, Id page = 0) const;
};
}  // namespace retas::studio::media::clip_detail
