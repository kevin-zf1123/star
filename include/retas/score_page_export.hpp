#pragma once
#include "score.hpp"
#include "batch_image_codec.hpp"

namespace retas {
// Accepted values are explicit: native ScoreImage never initializes these
// two CScorePrint fields. Any nonzero value selects the corresponding branch.
struct ScorePageSettings {
    int three_seconds, all_frames;
};
struct ScorePageLayout {
    int pages{}, rounded_layers{}, half_frames{}, capacity{}, first{}, end{};
    int width{}, height{}, first_right{};
};
ScorePageLayout score_page_layout(const ScoreData&, int page, ScorePageSettings);
struct ScorePageMetadata {
    Bytes title, episode;
};
// Explicit replacement for the original desktop GDI font environment.
// Uses the optional platform font backend without starting a window.
struct ScorePageFont {
    std::string family{"MS UI Gothic"};
    int dpi{96}, screen_dpi{96};
};
DocumentData render_score_page(const ScoreData&, int page, ScorePageSettings, const ScorePageMetadata&,
                               const ScorePageFont&, std::stop_token = {});

// Ordered registered sources. Metadata belongs to the source association,
// not to a newly cloned output CutFolder. All inputs are snapshotted before
// the first font/codec callback; extra protected paths include associated files.
struct ScorePageSource {
    const ScoreData* data{};
    std::filesystem::path path;
    ScorePageMetadata metadata;
    std::vector<std::filesystem::path> protected_paths;
};
struct ScorePageResult {
    std::size_t source{};
    int page{};
    std::filesystem::path path;
    std::size_t bytes{};
    bool saved{};
    std::string error;
};
// Output is the current CUT directory. An empty/unmatched format selects CEL;
// a matched ordinary category1 descriptor selects its first extension.
// Ordinary save failures are reported per page and later pages continue.
// Cancellation, safety/resource rejection and page preparation errors abort.
std::vector<ScorePageResult> export_score_pages(std::span<const ScorePageSource>,
                                                const std::filesystem::path& output_directory, ScorePageSettings,
                                                const ScorePageFont&, std::string_view format,
                                                BatchImageCodecs = default_batch_image_codecs(), std::stop_token = {});
}  // namespace retas
