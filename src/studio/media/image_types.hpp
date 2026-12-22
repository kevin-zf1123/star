#pragma once
#include "../paths.hpp"
#include "../project/labels.hpp"
#include <algorithm>

namespace retas::studio::media {
inline bool image_extension(const fs::path& file) {
    auto ext = ascii_lower(utf8(file.extension()));
    constexpr std::string_view types[] = {".clip", ".cel",  ".dga", ".psd", ".psb", ".tga", ".tif",  ".tiff",
                                          ".jpg",  ".jpeg", ".png", ".bmp", ".dib", ".exr", ".heif", ".heic",
                                          ".webp", ".avif", ".gif", ".jp2", ".jxl", ".sgi", ".pic",  ".rla"};
    return std::ranges::find(types, ext) != std::end(types);
}
}  // namespace retas::studio::media
