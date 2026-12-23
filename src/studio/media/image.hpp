#pragma once
#include "image_types.hpp"
#include "retas/archive.hpp"
#include "retas/native_preference_host.hpp"
#include <spiderui/ui.hpp>
#include <functional>

namespace retas {
struct DocumentData;
}
namespace retas::studio::media {
struct LayerItem {
    std::int64_t id{};
    std::string name;
    unsigned level{};
    bool visible{}, folder{}, animation{};
};
struct TimedImage {
    unsigned first{};
    std::int64_t image{};
    std::string label;
};
struct ImageTrack {
    std::int64_t id{};
    std::string name;
    bool visible{};
    std::vector<TimedImage> holds;
    const TimedImage* at(unsigned frame) const {
        auto pos = std::ranges::upper_bound(holds, frame, {}, &TimedImage::first);
        return pos == holds.begin() ? nullptr : &*std::prev(pos);
    }
};
struct ClipPlayback;
struct LayerCatalog {
    std::vector<LayerItem> items;
    unsigned fps{}, frames{}, tracks{};
    std::string title;
    std::vector<ImageTrack> timeline;
    std::shared_ptr<const ClipPlayback> playback;
};
LayerCatalog layer_catalog(const fs::path&);
spiderui::Picture reference_layer(const fs::path&, std::int64_t id);
struct ReferenceImage {
    spiderui::Picture picture;
    bool saved_preview{};
    std::shared_ptr<const LayerCatalog> layers;
};
DocumentData reference_pixels(const spiderui::Image&);
DocumentData reference_document(const fs::path&);
DocumentData editable_document(const fs::path&, NativePreferenceEncoding, bool& simplified);
ReferenceImage decode_image(const fs::path&);
ReferenceImage subview_image(const fs::path&);
ReferenceImage thumbnail(const fs::path&, unsigned edge);
#ifdef __APPLE__
spiderui::Picture system_thumbnail(const fs::path&, unsigned edge);
#endif
// Return an empty picture to try the portable codecs instead.
spiderui::Picture system_image(const fs::path&);
// Capture the host clipboard only on explicit user action. The returned
// reader owns its source while a background job decodes the image.
using ClipboardReader = std::function<spiderui::Picture()>;
ClipboardReader clipboard_image();
std::uint64_t clipboard_revision();
#ifdef STAR_USE_OPENEXR
spiderui::Picture exr_image(const fs::path&);
#endif
Bytes bookmark(const fs::path&);
struct Access {
    fs::path file;
    std::shared_ptr<void> scope;
};
Access resolve(const fs::path&, const Bytes& bookmark);
}  // namespace retas::studio::media
