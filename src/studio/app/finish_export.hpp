#pragma once
#include "print.hpp"
#include "retas/studio/render.hpp"
#include "../paths.hpp"
#include "../project/file_rename.hpp"
#include "retas/raster_export.hpp"
#include <spiderui/ui.hpp>
#include <atomic>
#include <future>
#include <map>
#include <set>

namespace retas::studio::finish {
enum class Group { Layout, Key, Animation, Background };
enum class Format { Cel, Png, Bmp, Jpeg, Sgi, Pic, Tiff, Tga, Yuv, Pict };
enum class VectorMode { Vector, Binary, Raster };
struct Style {
    VectorMode vectors{VectorMode::Binary};
    bool binary_raster{true}, join{}, change_main{};
    unsigned vector_level{100}, raster_level{100}, main_color{};
    double gap_mm{.5};
    std::array<bool, 16> include = RasterExportOptions{}.include;
    bool operator==(const Style&) const = default;
};
struct Options {
    Format format{Format::Tga};
    std::array<bool, 4> selected{false, false, true, false};
    std::array<Style, 4> style{};
    bool white{true}, margins{}, skip_empty{true}, exposed{}, enabled{}, core_sheet{true}, sheet_images{};
    bool compressed{true}, pal{}, interlaced{}, png16{}, zip{};
    int jpeg_quality{100};
    bool operator==(const Options&) const = default;
};
std::string_view suffix(Format);
bool opaque(Format);
std::future<void> export_image(const Project&, DrawingId, const fs::path&, Format);
std::optional<Group> category(const Drawing&);
DocumentData prepare(DocumentData, const Style&, bool margins, NativePreferenceEncoding, std::stop_token);
Raster flatten(const DocumentData&, bool white, std::stop_token);
struct Film {
    fs::path relative;
    std::string number;
    Group group{};
    DocumentData data;
    std::vector<std::pair<std::size_t, std::size_t>> starts;
};
struct Result {
    fs::path directory;
    std::size_t pictures{}, pages{}, unmatched{}, nonstandard{};
    bool core{};
};
struct Progress {
    std::atomic_size_t done{};
    std::size_t total{};
    std::stop_source stop;
    std::atomic_bool publishing{};
};
struct Plan {
    Options options;
    std::optional<ScoreData> score, core_score;
    std::optional<ProjectMetadata> metadata;
    std::vector<std::size_t> core_order;
    NativePreferenceEncoding encoding;
    std::vector<Film> films;
    std::set<fs::path> folders;
    std::string stem;
    std::size_t unmatched{}, nonstandard{};
    print::Settings page;
    print::CueLegend legend;
    static Plan capture(const Project&, const Options&, const ExportNames& = {});
    static std::vector<fs::path> output_paths(const Project&, const Options&, std::set<fs::path>& core);
    Result write(const fs::path&, Progress&) &&;
};
// Full-size output and area-filtered reductions. Both panes use the same
// paper coordinates regardless of which level is sampled on this display.
struct PreviewPage {
    std::vector<spiderui::Picture> levels;
    std::shared_ptr<const DocumentData> vectors;
    spiderui::Picture at_scale(double pixels_per_sample) const;
};
using Page = std::shared_ptr<const PreviewPage>;
struct Preview {
    Page before, after;
    std::string error;
};
struct Sample {
    DocumentData drawing;
    NativePreferenceEncoding encoding;
    bool margins{};
    // Private to the single preview worker for the selected drawing.
    Page original;
    std::map<std::uint64_t, std::vector<Raster>> coverage;
};
Preview preview(Sample&, const Style&, std::stop_token);
DocumentData prepare_preview(Sample&, const Style&, std::stop_token);
struct ZoomRegion {
    std::shared_ptr<const DocumentData> vectors;
    Rect area;
    int scale{};
    bool operator==(const ZoomRegion&) const = default;
};
spiderui::Picture draw_region(const ZoomRegion&, std::stop_token);
struct Detail {
    ZoomRegion region;
    spiderui::Picture image;
    std::future<spiderui::Picture> rendering;
    std::stop_source stop;
    void clear();
};
struct Dialog {
    ExportNames names;
    bool visible{}, details{}, preview_pending{};
    std::array<std::size_t, 4> counts{};
    Group group{Group::Animation};
    Options draft, initial;
    Style previous;
    float scroll{};
    std::string name, error, color, gap;
    fs::path parent;
    std::shared_ptr<void> access;
    std::uint64_t serial{}, preview_generation{};
    std::stop_source preview_stop;
    std::future<std::pair<std::uint64_t, Preview>> preview;
    std::shared_ptr<Sample> source;
    std::array<Detail, 2> detail;
    struct Pinch {
        spiderui::Id pane{};
        double zoom{};
        spiderui::Point pan{};
    };
    std::optional<Pinch> pinch;
    DrawingId sample{};
    void changed();
};
struct Job {
    std::future<Result> writing;
    std::shared_ptr<Progress> progress;
    std::optional<Result> result;
    std::string error;
};
}  // namespace retas::studio::finish
