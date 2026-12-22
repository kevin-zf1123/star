#pragma once
#include "retas/document.hpp"

namespace retas_test {
// A canonical save can generate a new thumbnail for a drawable page. An
// unsupported page must keep the complete source preview. Validate all
// generated records, including their sizes, order and section boundaries.
inline bool saved_preview(const retas::DocumentData& saved, const retas::Bytes& original) {
    if (saved.preview == original)
        return true;
    retas::Reader reader(saved.preview);
    for (const auto tag : {1, 2, 4}) {
        if (tag == 4 && saved.dga)
            break;
        if (reader.u16() != tag)
            return false;
        const auto image = retas::decode_offscreen(reader);
        const int width = tag == 1 ? 128 : tag == 2 ? 64 : 160, height = width * 3 / 4;
        if (image.width < 1 || image.height < 1 || image.width > width || image.height > height ||
            (image.width != width && image.height != height) || image.depth != 32)
            return false;
    }
    return !reader.remaining();
}

// DGA re-encodes the offscreen using zlib's default level. Require every
// native byte, including off-page padding, to survive decompression.
inline bool same_raster_payload(const retas::Plane& before, const retas::Plane& after, bool dga) {
    if (!dga)
        return before.specific == after.specific;
    retas::Reader a(before.specific), b(after.specific);
    const auto left = retas::decode_offscreen(a), right = retas::decode_offscreen(b);
    if (a.rest() != b.rest() || left.width != right.width || left.height != right.height || left.depth != right.depth ||
        left.color_order != right.color_order || left.resolution != right.resolution ||
        left.tiles.size() != right.tiles.size())
        return false;
    for (const auto& [coord, block] : left.tiles)
        if (*block != *right.tiles.at(coord))
            return false;
    return true;
}
}  // namespace retas_test
