#pragma once
#include "image.hpp"
#include <set>
#include <functional>
#include "retas/studio/project.hpp"
namespace retas::studio::media {
struct ClipImage {
    spiderui::Picture native;
    Bytes preview;
};
// Passive previews, catalogs and drawing imports read only embedded artwork.
enum class ClipView { Stored, Thumbnail, Subview };
ClipImage read_clip_image(const fs::path&, ClipView = ClipView::Stored);
// Only an explicitly opened preview retains a document reader. Indexing many
// files in a reference folder must not hold every SQLite database or file open.
struct ClipPlayback {
    struct Page {
        std::string title;
        double fps{};
        int first{};
        unsigned frames{}, current{};
        TimelineStage tree;
        std::set<StageId> visible;
        std::vector<ImageTrack> lanes;
        unsigned exposure(unsigned frame, const std::set<StageId>& included, bool apply_camera = true) const;
    };
    std::size_t active{};
    std::vector<Page> pages;
    std::function<spiderui::Picture(const Page&, unsigned, const std::set<StageId>&, bool)> composite;
    spiderui::Picture render(const Page& page, unsigned frame, const std::set<StageId>& included,
                             bool apply_camera = true) const {
        return composite(page, frame, included, apply_camera);
    }
};
LayerCatalog clip_catalog(const fs::path&, bool playback = false, std::shared_ptr<void> lease = {});
spiderui::Picture clip_layer(const fs::path&, std::int64_t id);
std::optional<ImportedAnimation> read_clip_animation(const fs::path&, NativePreferenceEncoding);
// A scan companion must be a still. Do not bind any external media on discovery.
std::optional<ImportedAnimation> read_clip_still(const fs::path&, NativePreferenceEncoding);
// Explicit document open can also bind local audio and movie tracks.
std::optional<ImportedAnimation> read_clip_document(const fs::path&, NativePreferenceEncoding);
// A template reads the sheet structure, stationary artwork and potential
// backing cels. No footage, light-table snapshots or moving art is needed.
std::optional<ImportedAnimation> read_clip_template(const fs::path&, NativePreferenceEncoding, BaseInfo& canvas);
Bytes encode_clip(const ImportedAnimation&, NativePreferenceEncoding, ClipLayout* written = nullptr,
                  const ClipLayout* original = nullptr);
}  // namespace retas::studio::media
