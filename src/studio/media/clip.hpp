#pragma once
#include "image.hpp"
#include "retas/studio/project.hpp"
namespace retas::studio::media {
struct ClipImage {
    spiderui::Picture native;
    Bytes preview;
};
// Read only embedded resources. A link inside a CLIP is never permission
// to read a movie, other clip, or external document on this machine.
ClipImage read_clip_image(const fs::path&);
LayerCatalog clip_catalog(const fs::path&);
spiderui::Picture clip_layer(const fs::path&,std::int64_t id);
std::optional<ImportedAnimation> read_clip_animation(const fs::path&,NativePreferenceEncoding);
} // namespace retas::studio::media
