#pragma once
#include "content_id.hpp"
#include "animation_paper.hpp"
#include "stage.hpp"
#include "review.hpp"
#include "projection.hpp"
#include "paper_anchor.hpp"
#include "production.hpp"
#include "retas/stylos_pen.hpp"
#include "retas/pressure_setting.hpp"
#include "retas/preview.hpp"
#include "retas/fill.hpp"
#include <future>
#include "media.hpp"
#include "profile.hpp"
#include <atomic>
#include <set>
#include <map>
#include <compare>
#include <filesystem>
#include <span>

namespace retas::studio {
namespace media {
struct ClipLayout;
struct SpiderFile;
}
struct Thumbnail;
using DrawingId = std::uint64_t;
enum class FilmStage { Layout, Key, Supervisor, Chief, Direction, Animation, Cover, Table, Background };
inline constexpr auto film_stage_count = std::size_t(FilmStage::Table);
constexpr bool assignable_stage(FilmStage stage) {
    return stage >= FilmStage::Layout && stage <= FilmStage::Cover;
}
// A version belongs to one registered film, regardless of how often it is
// exposed. The ATS assignment of that film is a separate record.
struct FilmVersion {
    std::string id;
    DrawingId owner{}, image{};
    FilmStage stage{};
    bool primary{}, complete{};
    std::string person, name;
    bool operator==(const FilmVersion&) const = default;
};
// Display-only override of a contiguous inbetween exposure. The authored
// resolution, delivery, numbering and assignment grids never consult it.
struct FilmDisplay {
    std::size_t track{}, first{}, last{};
    DrawingId owner{}, image{};
    FilmStage stage{};
    std::string version;
    bool operator==(const FilmDisplay&) const = default;
};
// An exposed scan retains its original CF06 identity. Its editable pixels
// are saved separately, with the association in the project's metadata.
struct ImportedAnimation;
struct RootPicture {
    std::filesystem::path source, working;
};
struct PictureEdit {
    std::filesystem::path file;
    std::shared_ptr<const Bytes> bytes;
    std::shared_ptr<const media::ClipLayout> layout;
    std::shared_ptr<const EncodedReference> scan;
    std::shared_ptr<const media::SpiderFile> spider;
    // A root tab owns its original still-image metadata, independent of the
    // host cut's paper, color profile, clock and animation timeline.
    std::shared_ptr<const ImportedAnimation> still_properties;
};
struct Drawing {
    DrawingId id{};
    std::string name, track, number;
    std::optional<ScoreBank> bank;
    std::shared_ptr<Document> document;
    // During a timeline move the durable path and CF06 ordinal remain the
    // source until a checked, whole-cut publication succeeds.
    bool relocating{};
    bool reference_only{}, pending_registration{};
    std::shared_ptr<const Bytes> source_image;
    std::optional<std::size_t> registration;
    std::optional<Version> pinned, available;
    std::filesystem::path watched_file;
    std::int32_t position{};
    std::shared_ptr<const Bytes> ink_source;
    bool ink_mismatch{};
    // Only the immutable original revision may reuse previews across opens.
    std::optional<ContentId> source_id;
    std::optional<NativePreviewOptions> saved_preview;
    // Names too long for an SXF cell can still round-trip to the CLIP folder.
    std::string clip_name, clip_track;
    bool stationary{};
    // An unassigned CLIP cel belongs to a folder, never to a timing column.
    // Zero denotes the root. Empty means a normal registered film.
    std::optional<std::uint64_t> loose_parent{};
    std::shared_ptr<const PictureEdit> picture;
    bool root_picture() const { return picture && picture->still_properties; }
};
// Film identity follows the actual drawing folder. A sheet column can be
// renamed or can explicitly map one exposure to a different folder.
struct DraftLane {
    std::string name;
    bool visible{true}, locked{};
    // Sparse keys. Zero ends a hold. Values refer to live film identity,
    // including while the film moves between native folders.
    std::map<std::size_t, DrawingId> keys;
    bool operator==(const DraftLane&) const = default;
    DrawingId at(std::size_t frame) const;
};
using TimelinePoint = std::pair<std::size_t, std::size_t>;
struct TimelineSpan {
    TimelinePoint source, target;
    std::size_t count{};
    DrawingId drawing{};
};
enum class TimelineEdge { First, Last };
struct TimelineMove {
    ScoreBank bank{};
    bool copy{}, overwrite{};
    std::vector<TimelineSpan> spans;
    std::uint64_t sheet{}, mappings{}, timeline{};
    // For a trim, source identifies the original key. Target and count
    // describe the complete resulting interval, including both endpoints.
    std::optional<TimelineEdge> edge;
};
struct FilmTrack {
    std::optional<ScoreBank> bank;
    std::string name;
    auto operator<=>(const FilmTrack&) const = default;
};
using FilmSelection = std::set<FilmTrack>;
// A track can describe its own contents or provide a version of another
// track. The latter is evaluated against the current sheet as timing changes.
struct TrackRole {
    FilmStage stage{FilmStage::Supervisor};
    std::optional<FilmTrack> target;
    bool by_number{};
    // Only set after moving a folder. SXF columns retain their own bank
    // and name even if the corresponding catalog has a new address.
    std::optional<FilmTrack> source_column, target_column;
    bool operator==(const TrackRole&) const = default;
};
struct TrackPair {
    DrawingId owner{}, image{};
    std::size_t first{}, last{};
};
using TrackRoles = std::map<FilmTrack, TrackRole>;
struct Placement {
    ScoreBank bank;
    std::size_t track, frame;
};
struct MissingExposure {
    Placement first;
    std::string track_name, label;
    std::size_t occurrences{};
};
struct ExposureReport {
    std::size_t numbered{}, resolved{};
    std::vector<MissingExposure> missing;
};
struct ReferencePose {
    double a{1}, b{}, x{}, y{};
    bool operator==(const ReferencePose&) const = default;
    ContinuousViewPoint map(ContinuousViewPoint) const;
    Homography matrix() const { return {{a, -b, x, b, a, y, 0, 0, 1}}; }
    ReferencePose inverse() const;
};
enum class ReferenceScope { Shared, Drawing };
// DrawingId names the shared pixels. A nonzero registration addresses one
// placement, even after rows have been reordered or moved to another table.
// Passing only the drawing retains the first-match API for source navigation.
struct ReferenceKey {
    DrawingId drawing{};
    std::uint32_t registration{};
    constexpr ReferenceKey(DrawingId id = 0, std::uint32_t entry = 0) : drawing(id), registration(entry) {}
    explicit operator bool() const { return drawing != 0; }
    auto operator<=>(const ReferenceKey&) const = default;
};
struct Reference {
    DrawingId id{};
    unsigned opacity{};
    bool tracked{};
    bool visible{true};
    ReferenceScope scope{ReferenceScope::Shared};
    ReferencePose pose{};
    bool flip_x{}, flip_y{};
    PreviewReferenceMode mode{PreviewReferenceMode::Color};
    unsigned tint{};
    // Source pixels first pass through the perspective map and then through
    // the independent angle, scale and position controls.
    Homography warp{};
    // Keep a manually adjusted follow row independent of subsequent defaults.
    bool follow_opacity_override{};
    // Unset follows the preference for newly registered light-table sheets.
    std::optional<bool> multiply;
    std::uint32_t registration{};
    ReferenceKey key() const { return {id, registration}; }
    bool matches(ReferenceKey k) const { return id == k.drawing && (!k.registration || registration == k.registration); }
    Homography matrix() const { return pose.matrix() * warp; }
    Reference transformed(const Homography& delta) const;
    bool operator==(const Reference&) const = default;
};
// Display choices belong to a cut. A glance at another cel must never
// reorder its registrations or replace its stored opacity and tint.
struct LightDisplay {
    bool hidden{}, show_all{}, onion{true}, color_onion{true};
    unsigned earlier{0x22aa55}, later{0x378be6};
    std::set<int> steps{-1, 1};
    bool operator==(const LightDisplay&) const = default;
};
// The editable page is not a registration. Keep its local stack position
// and preview-only style even when every reference is temporarily hidden.
struct WorkingSheet {
    std::size_t above{};
    unsigned opacity{100};
    bool visible{true}, half{};
    bool operator==(const WorkingSheet&) const = default;
};
struct LightVersion {
    std::uint64_t revision{};
    LightDisplay display;
    bool operator==(const LightVersion&) const = default;
};
struct LightSnapshot {
    LightVersion version;
    unsigned opacity{100};
    bool following{};
    struct Item {
        std::string owner, file;
        Reference reference;
    };
    std::vector<Item> items;
    struct Pin {
        std::string key, name;
        Version frozen;
    };
    std::vector<Pin> pinned;
    struct Record {
        std::string owner, image;
        FilmVersion value;
    };
    struct Draft {
        std::string name;
        bool visible{true}, locked{};
        std::map<std::size_t, std::string> keys;
    };
    ScoreProtection protection;
    std::vector<Draft> drafts;
    struct PageTracks {
        ScoreProtection protection;
        std::vector<Draft> drafts;
    };
    std::map<std::size_t, PageTracks> inactive;
    std::vector<Record> versions;
    TrackRoles track_roles;
    std::map<std::string, WorkingSheet> working;
};
struct SavedLight {
    LightVersion version;
    ProjectMetadata metadata;
};
enum class OriginalStatus { Ready, NoKey, NotFound, Multiple, DuplicateNumber };
struct OriginalMatch {
    OriginalStatus status{OriginalStatus::NoKey};
    std::optional<DrawingId> id;
};
struct DrawingKey {
    DrawingId id{};
    std::uint64_t generation{};
    bool operator==(const DrawingKey&) const = default;
};
struct WrittenDrawing {
    DrawingKey key;
    std::filesystem::path path;
    std::string name;
    std::shared_ptr<const DocumentData> baseline;
    std::shared_ptr<const Bytes> ink;
    NativePreviewOptions preview;
    std::shared_ptr<const PictureEdit> picture;
    std::shared_ptr<ProjectMetadata> clock_metadata;
};
struct WrittenSheet {
    std::filesystem::path path;
    std::unique_ptr<ScoreDocument> snapshot;
    Bytes bytes;
    std::shared_ptr<ProjectMetadata> clock_metadata;
};
enum class ExpressionColor : std::uint8_t { Color, Gray, Monochrome };
enum class PaperTemplate : std::uint8_t { Blank, SketchAndInk, AnimationLines };
struct PaperSettings {
    std::optional<std::array<Length, 2>> dimensions;
    std::optional<std::uint32_t> rgb{0xffffff};
    bool separate_layer{};  // DGA and CEL have no CSP paper object.
    ExpressionColor expression{};
    PaperTemplate layers{};
    ColorProfile profile;
};
struct CutStructure;
struct CutSpec {
    std::string name{"C-001-0001"}, scene{"1"}, cut{"1"};
    int width{1920}, height{1080}, tracks{1}, frames{24}, drawings{1}, hold{1};
    double dpi{144};
    std::uint16_t fps{24};
    ScoreBank bank{ScoreBank::Derived};
    bool vector{true};
    PaperSettings paper;
    std::optional<AnimationPaper> frames_on_paper;
    std::shared_ptr<const CutStructure> structure{};
};
// A decoded animation book is imported into a detached, editable cut.
// Source names are kept separately from safe file components and SXF labels.
struct ImportedFilm {
    std::string name;
    DocumentData drawing;
    bool current{};
    std::string light_key;
};
struct ImportedTrack {
    std::string name;
    bool visible{true};
    std::vector<ImportedFilm> films;
    std::vector<std::string> sequence;
    bool stationary{};
};
struct ImportedTimeline {
    std::string name;
    double fps{};
    int first{}, current{}, track{};
    // Columns follow the shared animation folder list, even when the track
    // chains are in different orders on different timelines.
    std::vector<std::vector<std::string>> columns;
    unsigned scene{1}, cut{1}, guide{6};
    TimelineStage stage;
};
// CSP paper is canvas stationery. It is independent of cel exposure and
// can be hidden without deleting the layer or losing its native color.
struct ClipPaper {
    std::string name{"用紙"};
    std::array<std::uint32_t, 3> color{UINT32_MAX, UINT32_MAX, UINT32_MAX};
    unsigned opacity{256};
    bool visible{true};
    bool operator==(const ClipPaper&) const = default;
};
struct CutStructure {
    TimelineStage stage;
    // Fixed sheets have independent editable artwork and cover the entire cut.
    std::map<StageId, DocumentData> fixed;
    std::optional<ClipPaper> paper;
    StageId drawing{};
};
struct LooseFilm {
    StageId parent{};
    ImportedFilm film;
};
struct ImportedAnimation {
    std::string name;
    std::filesystem::path source;
    int fps{}, current{}, track{};
    std::vector<ImportedTrack> tracks;
    std::vector<LooseFilm> loose;
    ColorProfile color;
    std::vector<ImportedTimeline> timelines;
    std::size_t selected{};
    std::optional<DocumentData> still;
    bool requires_copy{};
    std::vector<MediaClip> media;
    bool incomplete_media{};
    std::optional<ClipPaper> paper;
    ExpressionColor expression{};
    std::shared_ptr<media::ClipLayout> source_layout;
    std::optional<LightSnapshot> light_table;
    bool light_changed{};
    std::optional<AnimationPaper> frames_on_paper;
    std::int64_t work_time_ms{};
    // An animation can have a canvas and a timeline before its first cel.
    std::optional<BaseInfo> empty_canvas;
};
// A document owns one set of drawings. Each timeline has its own exposure
// sheet, origin, editing cursor and undo history.
struct TimelineInfo {
    std::string name;
    int first{};
    ScoreBank bank{ScoreBank::Derived};
    double source_fps{};
    int source_frames{};
};
struct TimelineRevision {
    std::size_t current{};
    std::uint64_t structure{};
    std::vector<std::uint64_t> pages;
    bool operator==(const TimelineRevision&) const = default;
};
struct DrawingRange {
    ScoreBank bank;
    std::size_t track, frame, tracks, frames;
};
struct NewDrawings {
    std::uint64_t revision{}, mappings{};
    std::size_t before{};
    std::vector<Drawing> drawings;
};
class StarPackage;
struct CutDelivery {
    TimelineRevision timelines;
    std::shared_ptr<const Bytes> clip_bytes, psd_bytes;
    std::shared_ptr<const media::SpiderFile> spider;
    std::shared_ptr<const media::ClipLayout> clip_layout;
    std::optional<ClipPaper> clip_paper;
    std::shared_ptr<StarPackage> package;
    std::filesystem::path project_file;
    std::filesystem::path directory, sheet, xdts;
    std::vector<WrittenDrawing> saved;
    std::map<DrawingId, std::size_t> registrations;
    std::map<std::filesystem::path, Bytes> catalogs;
    std::map<DrawingId, std::filesystem::path> relocated;
    // Final cut-relative folder -> published folder. An empty source is a new track.
    std::map<std::filesystem::path, std::filesystem::path> track_folders;
    std::optional<Production> saved_production;
    std::filesystem::path saved_production_path;
    std::set<DrawingId> withdrawn;
    bool update_directory{};
    std::uint64_t sheet_revision{}, mapping_generation{};
    LightVersion light;
    Bytes sheet_bytes;
    MediaWrite media;
    ProjectMetadata metadata;
    std::size_t drawing_count{}, missing_labels{};
    bool working{};
};
struct OpenOptions {
    NativePreferenceEncoding encoding{65001};
    std::optional<std::size_t> history_depth;
    std::size_t xdts_table{};
    unsigned load_threads{};  // 0 selects host concurrency
    // Extra display-only formats can be supplied by the frontend. The
    // original reference file remains the project's durable asset.
    DocumentData (*decode_reference)(const std::filesystem::path&){};
    // Only an explicitly chosen folder may become an empty project.
    bool allow_empty_folder{};
    // A directly opened picture becomes a detached RGB drawing. Images
    // discovered inside a cut keep their existing reference semantics.
    DocumentData (*decode_picture)(const std::filesystem::path&, NativePreferenceEncoding, bool& simplified){};
};
// Read-only source pages belong to the cut, independently of the exposure grid.
struct SheetImage {
    std::filesystem::path file;
    bool slip{};
};
struct WrittenProduction {
    std::filesystem::path path;
    std::optional<Production> previous;
    Production updated;
};
// Single-writer editing session. Switching a view never destroys a document.
class Project {
    std::vector<std::filesystem::path> image_files_;
    std::vector<SheetImage> sheet_images_;
    std::vector<Drawing> drawings_;
    struct Page {
        TimelineInfo info;
        std::unique_ptr<ScoreDocument> score;
        std::vector<DraftLane> drafts;
        TimelineStage stage;
    };
    std::vector<Page> pages_;
    static constexpr std::size_t maximum_cells = 8'000'000;
    std::size_t current_page_{};
    std::uint64_t page_generation_{}, saved_pages_{};
    template <class T> void set_sheet(T&& data) {
        auto score = std::make_unique<ScoreDocument>(std::forward<T>(data));
        if (pages_.empty())
            pages_.push_back({{"1"}, std::move(score), {}});
        else
            pages_[current_page_].score = std::move(score);
    }
    std::vector<std::uint8_t> timeline_archive(bool recovery = false, bool delivery = false) const;
    void restore_timelines(std::span<const std::uint8_t> bytes, bool recovery = false);
    void accept_timelines(const TimelineRevision&, const std::filesystem::path&);
    friend struct ProjectFiles;
    friend struct EditObservers;
    friend struct LightTableEdit;
    friend struct PanelDocumentScope;
    void note_file(const std::filesystem::path&);
    friend struct App;
    friend struct MoviePlan;
    friend class SessionArchive;
    friend class SymmetryStroke;
    friend class StrokeQueue;
    friend class SessionHistory;
    std::shared_ptr<StarPackage> package_, member_package_;
    std::shared_ptr<const Bytes> psd_bytes_;
    std::shared_ptr<const media::SpiderFile> spider_;
    // A temporary CLIP can link to media beside it in the same archive.
    std::shared_ptr<void> import_lease_;
    std::shared_ptr<const Bytes> clip_bytes_;
    std::shared_ptr<const media::ClipLayout> clip_layout_;
    std::optional<ClipPaper> clip_paper_{ClipPaper{}};
    std::optional<BaseInfo> empty_canvas_;
    std::int64_t work_time_ms_{};
    std::optional<AnimationPaper> frames_on_paper_;
    ExpressionColor expression_{};
    bool clip_copy_required_{};
    bool simplified_picture_{};
    static Project open_archive(std::shared_ptr<StarPackage>, OpenOptions, std::stop_token);
    static std::optional<Project> open_clip(const std::filesystem::path&, const OpenOptions&);
    enum class InputKind { Document, TrackFile };
    static Project read_input(const std::filesystem::path&, OpenOptions, std::stop_token, InputKind);
    ImportedAnimation clip_book(ScoreBank) const;
    void finish_clip(CutDelivery);
    std::filesystem::path root_, sheet_path_, source_, imported_from_;
    std::string cut_name_;
    bool working_cut_{};
    std::map<std::filesystem::path, Bytes> catalogs_;
    std::map<std::filesystem::path, std::filesystem::path> track_folders_;
    std::uint64_t mapping_generation_{}, saved_mappings_{};
    std::filesystem::path native_directory(const Drawing&) const;
    void restore_mappings();
    std::vector<ExposureBinding> saved_bindings(const std::map<DrawingId, std::filesystem::path>&,
                                                bool selected_only = false) const;
    std::future<CutDelivery> publish_relocations(std::optional<bool>, std::optional<ColorProfile>,
                                                 bool replace_current = false) const;
    std::future<CutDelivery> write_cut(const std::filesystem::path&, ScoreBank, bool working, std::optional<bool>,
                                       std::optional<ColorProfile>, const FilmSelection*,
                                       std::span<const std::filesystem::path> output_names = {},
                                       bool replace_current = false) const;
    std::optional<Production> production_;
    // While the sheet is being edited, production_ follows its live columns.
    // Keep the published layout for conditional ATS and task-only writes.
    std::optional<Production> published_production_;
    std::filesystem::path production_path_;
    std::string production_notice_;
    Bytes original_sheet_;
    std::shared_ptr<const Bytes> native_root_;
    OpenOptions options_;
    MediaTimeline media_;
    ProjectMetadata metadata_;
    ProjectMetadata timed_metadata() const;
    std::shared_ptr<ProjectMetadata> member_time(const std::filesystem::path&) const;
    void accept_time(std::shared_ptr<ProjectMetadata>);
    DrawingId active_{};
    std::uint64_t view_epoch_{};
    struct Binding {
        ScoreBank bank;
        std::size_t track;
        std::string name, label;
        auto operator<=>(const Binding&) const = default;
    };
    // An absent entry uses CF06/filename lookup. An empty value explicitly
    // leaves this number unresolved until the user chooses a film.
    std::map<Binding, std::optional<DrawingId>> mappings_;
    std::optional<Binding> binding(ScoreBank, std::size_t track, std::size_t frame) const;
    using FilmPosition = std::pair<std::size_t, std::size_t>;
    mutable std::map<FilmPosition, FilmDisplay> displays_;
    mutable std::uint64_t display_epoch_{}, display_sheet_{}, display_mappings_{};
    void check_displays() const;
    std::pair<std::size_t, std::size_t> film_interval(std::size_t track, std::size_t frame, DrawingId) const;
    struct TimingChange;
    void prepare_work_tracks(TimingChange&, std::size_t row, const std::string& title) const;
    void apply_track_names(const TimingChange&, bool forward);
    std::map<DrawingId, Drawing> withdrawn_;
    std::vector<DraftLane> drafts_;
    std::uint64_t timing_revision_{};
    void changed_timing();
    void mark_location(Drawing&);
    void apply_timing(const TimingChange&, bool forward);
    void commit_timing(std::shared_ptr<TimingChange>, std::optional<std::vector<ScoreLayer>> native);
    bool resize_film(const TimelineMove&, bool replace);
    bool timing_uses(const std::set<DrawingId>&) const;
    bool assign_number(const Binding&, std::size_t frame, DrawingId);
    std::vector<FilmVersion> versions_;
    TrackRoles track_roles_;
    std::uint64_t version_revision_{};
    void repair_primary(DrawingId, FilmStage);
    void versions_changed();
    std::vector<Reference> manual_;
    std::map<DrawingId, std::vector<Reference>> local_;
    std::map<DrawingId, WorkingSheet> working_;
    struct ClearedTables {
        std::uint64_t revision{}, mappings{};
        bool following{};
        std::vector<Reference> shared;
        std::map<DrawingId, std::vector<Reference>> local;
        std::map<DrawingId, WorkingSheet> working;
    };
    std::optional<ClearedTables> cleared_tables_;
    unsigned table_opacity_{100};
    std::optional<unsigned> original_opacity_;
    PaperAlignment paper_alignment_;
    void align_new_reference(Reference&, DrawingId owner) const;
    std::uint64_t light_revision_{};
    std::uint32_t next_registration_{1};
    std::uint32_t allocate_registration();
    LightDisplay display_;
    struct LightPreview {
        LightDisplay before, preview;
    };
    std::optional<LightPreview> light_preview_;
    LightVersion stored_light_;
    bool restored_light_{};
    std::map<DrawingId, std::filesystem::path> light_paths() const;
    LightSnapshot capture_light(const std::map<DrawingId, std::filesystem::path>&, bool selected_only = false) const;
    void load_light();
    void restore_light(const LightSnapshot&, std::map<std::string, DrawingId>);
    void track_original(std::optional<DrawingId>);
    std::optional<DrawingId> resolve_binding(const Binding&) const;
    std::optional<DrawingId> registered_film(const Binding&) const;
    Reference* find_reference(ReferenceKey, std::optional<ReferenceScope>, DrawingId owner = 0);
    bool follow_{}, blank_{};
    static void prepare_drawing(DocumentData&);
    void append(DocumentData, std::filesystem::path, std::string name);
    void build_sequence_sheet();

public:
    Project() = default;
    Project(const Project&) = delete;
    Project& operator=(const Project&) = delete;
    Project(Project&&) = default;
    Project& operator=(Project&&) = default;
    static Project create(int width, int height, double dpi, std::size_t count, bool drawing = true, OpenOptions = {});
    static Project create_single(const CutSpec&, OpenOptions = {});
    static Project picture(DocumentData, std::string title, bool paper, OpenOptions = {});
    bool simplified_picture() const { return simplified_picture_; }
    void detach_import(std::shared_ptr<void> lease = {});
    static Project from_animation(ImportedAnimation, OpenOptions = {});
    const std::filesystem::path& import_origin() const { return imported_from_; }
    static Project create_cut(const CutSpec&, OpenOptions = {});
    // An empty destination places a cel outside the Xsheet. New cels do not
    // change the active exposure, playhead or any existing frame ranges.
    std::vector<DrawingId> add_unexposed(FilmTrack destination, std::vector<ImportedFilm>, StageId parent = 0);
    DrawingId add_drawing(ScoreBank, std::size_t track, std::size_t frame, std::string number, bool vector);
    std::vector<MissingExposure> missing_in(DrawingRange) const;
    std::future<NewDrawings> prepare_drawings(DrawingRange, const CutSpec&) const;
    std::size_t attach_drawings(NewDrawings);
    const std::string& cut_name() const { return cut_name_; }
    std::uint64_t mapping_revision() const { return mapping_generation_; }
    bool requires_package_copy() const;
    bool packed() const { return bool(package_); }
    // Keep extracted members readable through asynchronous import. Their
    // paths are temporary and must never become independent save targets.
    std::shared_ptr<StarPackage> package_lease() const { return package_; }
    // A document opened from the cut browser retains the same archive writer.
    // Provider-owned temporary drops, in contrast, remain detached.
    void bind_member(std::shared_ptr<StarPackage>);
    bool package_member() const { return bool(member_package_); }
    std::filesystem::path picture_target() const;
    bool edit_picture(DrawingId);
    bool edited_pictures() const;
    std::optional<RootPicture> root_picture(const std::filesystem::path&) const;
    static Project read_root_picture(const RootPicture&, OpenOptions, std::stop_token = {});
    DrawingId attach_root_picture(Project&&);
    std::future<CutDelivery> publish_psd() const;
    bool folder_project() const { return packed() || (!root_.empty() && source_ == root_); }
    bool can_add_timeline() const { return sheet() || editable() || folder_project(); }
    bool first_sheet_pending() const { return folder_project() && sheet() && sheet_path_.empty(); }
    bool clip_file() const { return bool(clip_bytes_); }
    bool spider_file() const { return bool(spider_); }
    bool supports_plugin_objects() const;
    bool can_attach_spider() const;
    std::future<CutDelivery> publish_spider(const std::filesystem::path&, bool working,
                                            std::optional<ColorProfile> profile = {}, bool replace = false,
                                            bool replace_current = false,
                                            std::shared_ptr<const Thumbnail> thumbnail = {}) const;
    bool requires_clip_copy() const { return clip_copy_required_; }
    std::int64_t work_time_ms() const { return work_time_ms_; }
    void add_work_time(std::int64_t ms) {
        if (ms > 0 && ms <= INT64_MAX - work_time_ms_)
            work_time_ms_ += ms;
    }
    const std::optional<ClipPaper>& clip_paper() const { return clip_paper_; }
    bool set_paper_color(std::uint32_t rgb);
    bool set_paper(std::optional<ClipPaper>);
    std::uint32_t paper_color() const;
    const std::optional<AnimationPaper>& animation_paper() const { return frames_on_paper_; }
    bool changed_timeline_settings() const { return page_generation_ != saved_pages_; }
    void animation_paper(std::optional<AnimationPaper> value) {
        if (value && !value->valid())
            throw std::invalid_argument("animationPaper.invalid");
        if (frames_on_paper_ != value) {
            frames_on_paper_ = std::move(value);
            ++page_generation_;
        }
    }
    ExpressionColor expression() const { return expression_; }
    std::future<CutDelivery> publish_clip(const std::filesystem::path&, ScoreBank, bool working,
                                          std::optional<ColorProfile> profile = {}, bool replace = false,
                                          bool replace_current = false) const;
    // Explicitly accept the current disk revision, only for the open container.
    std::future<CutDelivery> replace_container(ScoreBank, std::optional<bool>, std::optional<ColorProfile>) const;
    bool working_cut() const { return working_cut_; }
    std::filesystem::path drawing_destination(DrawingId) const;
    void save_registrations();
    void save_mappings();
    // Names in the exact order used by detached deliveries, including the film folders.
    std::vector<std::filesystem::path> export_paths(const FilmSelection* = nullptr) const;
    // A delivery is detached unless requested as the first working save.
    // Capture on the editing thread, write the entire new directory off-thread.
    std::future<CutDelivery> publish_cut(const std::filesystem::path&, ScoreBank, bool working = false,
                                         std::optional<bool> minimum_width = {},
                                         std::optional<ColorProfile> profile = {},
                                         std::span<const std::filesystem::path> output_names = {}) const;
    // Export a detached subset of film folders. All sheet columns, keys and
    // assignment records survive, including those without a bundled drawing.
    std::future<CutDelivery> export_tracks(const std::filesystem::path&, ScoreBank, const FilmSelection&,
                                           std::optional<bool> minimum_width = {},
                                           std::optional<ColorProfile> profile = {},
                                           std::span<const std::filesystem::path> output_names = {}) const;
    void finish_cut(CutDelivery);
    static Project open(const std::filesystem::path&, OpenOptions = {}, std::stop_token = {});
    // Discovered project pictures are available to the subview without adding exposures.
    std::span<const std::filesystem::path> image_files() const { return image_files_; }
    bool has_sheet_view() const { return !pages_.empty() || !sheet_images_.empty(); }
    std::span<const SheetImage> sheet_images() const { return sheet_images_; }
    std::span<const Drawing> drawings() const { return drawings_; }
    const Drawing& drawing(DrawingId) const;
    const Drawing& active() const { return drawing(active_); }
    DrawingId active_id() const { return active_; }
    std::uint64_t view_epoch() const { return view_epoch_; }
    // Loose timing sheets may have neither a drawing nor a declared canvas.
    const BaseInfo* drawing_base() const {
        if (active_)
            return &active().document->data.base;
        return empty_canvas_ ? &*empty_canvas_ : nullptr;
    }
    bool editable() const { return active_ && !blank_ && !active().reference_only; }
    bool blank() const { return blank_; }
    void select_plane(std::size_t layer, std::size_t plane, bool reveal = true);
    std::optional<DrawingId> neighbor(DrawingId, int direction, bool wrap = false) const;
    std::optional<Placement> locate(DrawingId, ScoreBank preferred) const;
    bool current(DrawingKey) const;
    DrawingKey key(DrawingId id) const;
    MediaTimeline& media() { return media_; }
    const MediaTimeline& media() const { return media_; }
    const ProjectMetadata& metadata() const { return metadata_; }
    // A finished cut carries only the delivered sheet's composition.
    ProjectMetadata delivery_metadata() const;
    void save_profile(const std::filesystem::path&, const ColorProfile&);
    bool modified() const;
    void hide_drawing() {
        ++view_epoch_;
        blank_ = true;
    }
    void activate(DrawingId);
    void step(int direction);
    ScoreDocument* sheet() { return pages_.empty() ? nullptr : pages_[current_page_].score.get(); }
    const ScoreDocument* sheet() const { return pages_.empty() ? nullptr : pages_[current_page_].score.get(); }
    std::size_t timeline_count() const { return pages_.size(); }
    const TimelineStage& stage() const {
        static const TimelineStage empty;
        return pages_.empty() ? empty : pages_.at(current_page_).stage;
    }
    const TimelineStage& timeline_stage(std::size_t page) const { return pages_.at(page).stage; }
    void set_stage(TimelineStage);
    std::uint64_t stage_version() const { return page_generation_; }
    std::size_t current_timeline() const { return current_page_; }
    double timeline_rate(std::size_t index) const;
    int timeline_frames(std::size_t index) const;
    double frame_rate() const { return sheet() ? timeline_rate(current_page_) : 0.; }
    int frame_count() const { return sheet() ? timeline_frames(current_page_) : 0; }
    std::span<const DraftLane> timeline_drafts(std::size_t i) const {
        return i == current_page_ ? drafts_ : pages_.at(i).drafts;
    }
    const TimelineInfo& timeline_info(std::size_t i) const { return pages_.at(i).info; }
    const ScoreDocument& timeline_sheet(std::size_t i) const { return *pages_.at(i).score; }
    TimelineRevision timeline_revision() const;
    bool timelines_modified() const;
    void add_timeline(std::string name, int frames, int fps, bool copy_exposures = false,
                      ScoreBank bank = ScoreBank::Derived);
    void select_timeline(std::size_t index);
    void remember_timeline(ScoreBank, std::size_t track, std::size_t frame);
    const std::filesystem::path& sheet_path() const { return sheet_path_; }
    const std::filesystem::path& root() const { return root_; }
    NativePreferenceEncoding encoding() const { return options_.encoding; }
    std::optional<DrawingId> resolve(ScoreBank, std::size_t track, std::size_t frame) const;
    std::span<const DraftLane> draft_tracks() const { return drafts_; }
    std::size_t timeline_tracks() const;
    bool pending_relocations() const;
    bool draft_only(DrawingId) const;
    std::uint64_t timing_revision() const { return timing_revision_; }
    bool track_locked(ScoreBank, std::size_t row) const;
    std::string track_title(ScoreBank, std::size_t row) const;
    std::size_t add_track(ScoreBank, std::string title, StageId parent = 0);
    bool rename_track(ScoreBank, std::size_t row, std::string title);
    bool sheet_locked() const { return sheet() && sheet()->protection().sheet; }
    void lock_sheet(bool);
    void lock_track(ScoreBank, std::size_t row, bool);
    std::size_t add_draft(std::string name);
    // Append a lane if row == timeline_tracks(). An existing exposure is
    // never overwritten. Creating the film and its one-frame key is one edit.
    DrawingId new_draft(std::size_t row, std::size_t frame, std::string lane_name);
    void show_draft(std::size_t row, bool);
    void remove_draft(std::size_t row);
    bool set_draft(std::size_t row, std::size_t frame, DrawingId);
    bool mark_blank(ScoreBank, std::size_t row, std::size_t frame);
    bool cancel_exposure(ScoreBank, std::size_t row, std::size_t frame);
    std::optional<TimelineSpan> timeline_span(ScoreBank, TimelinePoint) const;
    TimelineMove plan_resize(ScoreBank, TimelinePoint, TimelineEdge, std::size_t frame) const;
    TimelineMove plan_move(ScoreBank, const std::set<TimelinePoint>&, TimelinePoint origin, TimelinePoint target,
                           bool copy) const;
    bool move_films(const TimelineMove&, bool replace = false);
    bool timing_changes_drawings(bool redo) const;
    bool replay_timing(bool redo);
    const FilmDisplay* display_at(ScoreBank, std::size_t track, std::size_t frame) const;
    std::optional<DrawingId> displayed(ScoreBank, std::size_t track, std::size_t frame) const;
    bool display_as(std::size_t track, std::size_t frame, FilmStage, DrawingId image = 0, std::string version = {});
    bool clear_displays();
    std::uint64_t display_revision() const {
        check_displays();
        return display_epoch_;
    }
    bool seek_display(ScoreBank, std::size_t track, std::size_t frame);
    ExposureReport exposure_report() const;
    std::optional<DrawingId> adjacent_exposure(ScoreBank, std::size_t track, std::size_t frame, int direction,
                                               bool wrap = false) const;
    std::vector<DrawingId> candidates(ScoreBank, std::size_t track, std::size_t frame, bool all_tracks = false) const;
    void map_exposure(ScoreBank, std::size_t track, std::size_t frame, DrawingId);
    std::optional<DrawingId> manual_mapping(ScoreBank, std::size_t track, std::size_t frame) const;
    bool unlinked(ScoreBank, std::size_t track, std::size_t frame) const;
    void clear_mapping(ScoreBank, std::size_t track, std::size_t frame);
    bool seek(ScoreBank, std::size_t track, std::size_t frame);
    // A nonzero owner addresses an existing light table without changing the focused drawing.
    std::vector<Reference> reference(std::span<const DrawingId> ids, ReferenceScope = ReferenceScope::Shared,
                                     DrawingId owner = 0);
    // Gap is measured before removing the source. Crossing to the shared
    // list turns a sheet-driven row into a fixed, explicitly registered one.
    bool move_reference(ReferenceKey, ReferenceScope from, ReferenceScope to, std::size_t gap, bool above = false,
                        DrawingId owner = 0);
    WorkingSheet working_sheet(DrawingId owner = 0) const;
    bool set_working_sheet(DrawingId owner, WorkingSheet);
    std::vector<Reference> light_rows(ReferenceScope) const;
    void unreference(ReferenceKey, std::optional<ReferenceScope> scope = {}, DrawingId owner = 0);
    std::vector<Reference> references(ReferenceScope, DrawingId owner = 0) const;
    bool set_reference_opacity(ReferenceKey, unsigned percent, std::optional<ReferenceScope> scope = {});
    bool set_reference_visible(ReferenceKey, bool visible, ReferenceScope);
    unsigned table_opacity() const { return table_opacity_; }
    bool table_opacity(unsigned);
    std::optional<Reference> reference_info(ReferenceKey, std::optional<ReferenceScope> scope = {},
                                            DrawingId owner = 0) const;
    // Preflight all targets before publishing any member of a checked group.
    bool configure_references(std::span<const Reference>, DrawingId owner = 0);
    bool configure_reference(const Reference&, DrawingId owner = 0);
    bool replace_reference(ReferenceKey from, DrawingId to, ReferenceScope, DrawingId owner = 0);
    void clear_references(std::optional<ReferenceScope> scope = {}, DrawingId owner = 0);
    bool has_light_tables() const;
    bool clear_all_references();
    bool can_restore_references() const;
    bool restore_cleared_references();
    std::uint64_t light_revision() const { return light_revision_; }
    bool place_exposure(ScoreBank, std::size_t track, std::size_t frame, DrawingId, std::string label = {});

    // Project images stay live. A frozen external image travels with the
    // project without granting filesystem access on the next workstation.
    std::span<const FilmVersion> film_versions() const { return versions_; }
    const TrackRoles& track_roles() const { return track_roles_; }
    FilmTrack film_track(ScoreBank, std::size_t row) const;
    // The recorded physical folder, relative to the cut. An empty
    // catalog is still a valid destination for an unexposed drawing.
    std::optional<std::filesystem::path> catalog_folder(const FilmTrack&) const;
    std::optional<std::pair<ScoreBank, std::size_t>> film_column(const FilmTrack&) const;
    std::optional<FilmStage> track_stage(const Drawing&) const;
    bool assign_track(const FilmTrack&, std::optional<TrackRole>);
    std::vector<TrackPair> track_pairs(const FilmTrack& source, const TrackRole& role) const;
    std::vector<std::pair<FilmStage, DrawingId>> related_films(DrawingId owner, std::size_t frame) const;
    std::uint64_t version_revision() const { return version_revision_; }
    const FilmVersion* film_version(std::string_view id) const;
    const FilmVersion* main_version(DrawingId, FilmStage) const;
    std::string bind_film(DrawingId owner, DrawingId image, FilmStage);
    std::string new_correction(DrawingId owner, FilmStage);
    std::string bind_image(DrawingId owner, FilmStage, std::string name, std::shared_ptr<const Bytes> cel);
    bool edit_version(FilmVersion);
    bool unbind_film(std::string_view id);
    DrawingId pin(Version, std::filesystem::path local_source = {});
    DrawingId insert_reference(Version, DocumentData, std::string name, DrawingId owner, ReferenceScope,
                               std::size_t gap, unsigned opacity, bool above = false);
    bool notify_version(DrawingId, Version);
    DrawingId update_pin(DrawingId);
    OriginalMatch original_at(std::size_t track, std::size_t frame) const;
    // Runtime preference for one original per drawing. Nullopt disables automatic
    // opacity on registration. It does not change the table-wide multiplier.
    void set_original_opacity(std::optional<unsigned> percent);
    std::optional<unsigned> original_opacity() const { return original_opacity_; }
    // Workspace defaults never rewrite registered light poses or timing data.
    const PaperAlignment& paper_alignment() const { return paper_alignment_; }
    void set_paper_alignment(PaperAlignment value) { paper_alignment_ = value; }
    void follow_original(bool);
    bool following() const { return follow_; }
    LightDisplay& light_display() { return display_; }
    const LightDisplay& light_display() const { return display_; }
    // Session-only preferences affect drawing and paging. File saves and
    // recovery checkpoints retain the supplied values for those fields.
    void preview_light_display(const LightDisplay& retained);
    LightVersion light_version() const;
    bool light_modified() const { return light_version() != stored_light_; }
    void set_light_defaults(bool show_all, const std::set<int>& steps);
    std::vector<Reference> references_for(DrawingId owner) const;
    // Active cel pixel edges to the starting sheet, even in single-sheet mode.
    Homography paging_transform(DrawingId owner, std::uint32_t registration = 0) const;
    std::vector<Reference> paging_references(DrawingId owner, unsigned owner_opacity,
                                             std::uint32_t registration = 0) const;
    std::vector<Reference> references() const;
    // Serialize publication per destination. Finish on the editing thread.
    std::future<WrittenDrawing> save_async(DrawingId, const std::filesystem::path&,
                                           std::optional<bool> minimum_line_width = {}, bool replace_current = false);
    bool finish_save(WrittenDrawing);
    void save(DrawingId, const std::filesystem::path&);
    std::future<void> export_png(DrawingId, const std::filesystem::path&) const;
    std::future<WrittenSheet> save_sheet_async(const std::filesystem::path&, bool replace_current = false) const;
    bool finish_sheet(WrittenSheet);
    void save_sheet(const std::filesystem::path&);
    void export_sheet(const std::filesystem::path&, ScoreBank, bool preserve_template = true) const;
    bool import_sheet(const XdtsSource&, ScoreBank);
    const std::filesystem::path& source_path() const { return source_; }
    const Production* production() const { return production_ ? &*production_ : nullptr; }
    const std::string& production_notice() const { return production_notice_; }
    const std::filesystem::path& production_path() const { return production_path_; }
    std::future<WrittenProduction> save_production_async(WorkEdits, std::filesystem::path copy = {}) const;
    void finish_production(WrittenProduction);
    void attach_production(const std::filesystem::path&, std::string_view expected_project = {});
    void export_assignment(const std::filesystem::path&, std::size_t track, std::size_t frame, std::string_view id,
                           const std::optional<std::string>& assignee, bool complete);
    bool stroke(DrawingKey, const StylosPenSettings&, std::uint64_t color, std::span<const VectorBrushStrokeSample>,
                const VectorBrushStrokeView& = {});
    bool erase(DrawingKey, const EraserSettings&, std::span<const VectorBrushStrokeSample>,
               const VectorEraserStrokeView& = {});
    bool bucket(DrawingKey, Point, Pixel, const FillSettings&, Rect* local_damage = nullptr, std::stop_token stop = {});
};
}  // namespace retas::studio
