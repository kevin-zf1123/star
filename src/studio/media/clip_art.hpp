#pragma once
#include "clip_source.hpp"

namespace retas::studio::media::clip_detail {
void read_pixels(ReaderState&, const Layer&, retas::Raster&);
std::shared_ptr<const retas::Raster> read_mask(ReaderState&, const Layer&);
struct ArtRow {
    Id id{};
    bool visible{};
    std::uint64_t parent{};
};
std::vector<ArtRow> read_art(ReaderState&, Id owner, bool select_visible, DocumentData* document = nullptr);
}  // namespace retas::studio::media::clip_detail
