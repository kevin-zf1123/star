#pragma once
#include "content_id.hpp"
#include "review.hpp"
#include "projection.hpp"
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

namespace retas::studio {
enum class Mode { Stylos, PaintMan, Combined };
using DrawingId = std::uint64_t;
enum class FilmStage { Layout, Key, Supervisor, Chief, Direction, Animation, Table, Background };
constexpr bool assignable_stage(FilmStage stage) {
    return stage>=FilmStage::Layout && stage<=FilmStage::Animation;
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
    std::size_t track{},first{},last{};
    DrawingId owner{},image{};
    FilmStage stage{};
    std::string version;
    bool operator==(const FilmDisplay&) const = default;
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
};
// Film identity follows the actual drawing folder. A sheet column can be
// renamed or can explicitly map one exposure to a different folder.
struct DraftLane {
    std::string name;
    bool visible{true}, locked{};
    // Sparse keys. Zero ends a hold. Values refer to live film identity,
    // including while the film moves between native folders.
    std::map<std::size_t,DrawingId> keys;
    bool operator==(const DraftLane&)const=default;
    DrawingId at(std::size_t frame) const;
};
using TimelinePoint=std::pair<std::size_t,std::size_t>;
struct TimelineSpan {
    TimelinePoint source,target;
    std::size_t count{};
    DrawingId drawing{};
};
enum class TimelineEdge { First, Last };
struct TimelineMove {
    ScoreBank bank{};
    bool copy{},overwrite{};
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
    Homography matrix() const { return {{a,-b,x, b,a,y, 0,0,1}}; }
    ReferencePose inverse() const;
};
enum class ReferenceScope { Shared, Drawing };
struct Reference {
    DrawingId id{};
    unsigned opacity{};
    bool tracked{};
    bool visible{true};
    ReferenceScope scope{ReferenceScope::Shared};
    ReferencePose pose{};
    bool flip_x{},flip_y{};
    PreviewReferenceMode mode{PreviewReferenceMode::Color};
    unsigned tint{};
    // Source pixels first pass through the perspective map and then through
    // the independent angle, scale and position controls.
    Homography warp{};
    // Keep a manually adjusted follow row independent of subsequent defaults.
    bool follow_opacity_override{};
    Homography matrix() const { return pose.matrix() * warp; }
    Reference transformed(const Homography& delta) const;
    bool operator==(const Reference&) const = default;
};
// Display choices belong to a cut. A glance at another cel must never
// reorder its registrations or replace its stored opacity and tint.
struct LightDisplay {
    bool hidden{}, show_all{}, onion{true}, color_onion{true};
    unsigned earlier{0x22aa55}, later{0x378be6};
    std::set<int> steps{-1,1};
    bool operator==(const LightDisplay&) const = default;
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
    struct Item { std::string owner, file; Reference reference; };
    std::vector<Item> items;
    struct Pin { std::string key, name; Version frozen; };
    std::vector<Pin> pinned;
    struct Record { std::string owner, image; FilmVersion value; };
    struct Draft {
        std::string name;
        bool visible{true}, locked{};
        std::map<std::size_t,std::string> keys;
    };
    ScoreProtection protection;
    std::vector<Draft> drafts;
    std::vector<Record> versions;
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
};
struct WrittenSheet {
    std::filesystem::path path;
    std::unique_ptr<ScoreDocument> snapshot;
    Bytes bytes;
};
struct CutSpec {
    std::string name{"C-001-0001"}, scene{"1"}, cut{"1"};
    int width{1920}, height{1080}, tracks{1}, frames{24}, drawings{1}, hold{1};
    double dpi{144};
    std::uint16_t fps{24};
    ScoreBank bank{ScoreBank::Derived};
    bool vector{true};
};
// A decoded animation book is imported into a detached, editable cut.
// Source names are kept separately from safe file components and SXF labels.
struct ImportedFilm { std::string name; DocumentData drawing; };
struct ImportedTrack {
    std::string name;
    bool visible{true};
    std::vector<ImportedFilm> films;
    std::vector<std::string> sequence;
};
struct ImportedAnimation {
    std::string name;
    std::filesystem::path source;
    int fps{},current{},track{};
    std::vector<ImportedTrack> tracks;
    ColorProfile color;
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
    std::shared_ptr<StarPackage> package;
    std::filesystem::path project_file;
    std::filesystem::path directory, sheet, xdts;
    std::vector<WrittenDrawing> saved;
    std::map<DrawingId, std::size_t> registrations;
    std::map<std::filesystem::path, Bytes> catalogs;
    std::map<DrawingId,std::filesystem::path> relocated;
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
    unsigned load_threads{}; // 0 selects host concurrency
    // Extra display-only formats can be supplied by the frontend. The
    // original reference file remains the project's durable asset.
    DocumentData (*decode_reference)(const std::filesystem::path&){};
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
    std::optional<ScoreDocument> sheet_;
    friend struct ProjectFiles;
    void note_file(const std::filesystem::path&);
    friend struct MoviePlan;
    friend class SessionArchive;
    friend class SymmetryStroke;
    friend class StrokeQueue;
    friend class SessionHistory;
    std::shared_ptr<StarPackage> package_;
    std::filesystem::path root_, sheet_path_, source_, imported_from_;
    std::string cut_name_;
    bool working_cut_{};
    std::map<std::filesystem::path, Bytes> catalogs_;
    std::uint64_t mapping_generation_{}, saved_mappings_{};
    std::filesystem::path native_directory(const Drawing&) const;
    void restore_mappings();
    std::vector<ExposureBinding> saved_bindings(const std::map<DrawingId, std::filesystem::path>&,
                                                bool selected_only=false) const;
    std::future<CutDelivery> publish_relocations(std::optional<bool>,std::optional<ColorProfile>)const;
    std::future<CutDelivery> write_cut(const std::filesystem::path&, ScoreBank, bool working,
                                        std::optional<bool>, std::optional<ColorProfile>,
                                        const FilmSelection*) const;
    std::optional<Production> production_;
    std::filesystem::path production_path_;
    std::string production_notice_;
    Bytes original_sheet_;
    std::shared_ptr<const Bytes> native_root_;
    OpenOptions options_;
    MediaTimeline media_;
    ProjectMetadata metadata_;
    DrawingId active_{};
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
    using FilmPosition=std::pair<std::size_t,std::size_t>;
    mutable std::map<FilmPosition,FilmDisplay> displays_;
    mutable std::uint64_t display_epoch_{},display_sheet_{},display_mappings_{};
    void check_displays() const;
    std::pair<std::size_t,std::size_t> film_interval(std::size_t track,std::size_t frame,DrawingId) const;
    struct TimingChange;
    std::map<DrawingId,Drawing> withdrawn_;
    std::vector<DraftLane> drafts_;
    std::uint64_t timing_revision_{};
    void changed_timing();
    void mark_location(Drawing&);
    void apply_timing(const TimingChange&,bool forward);
    void commit_timing(std::shared_ptr<TimingChange>,std::optional<std::vector<ScoreLayer>> native);
    bool resize_film(const TimelineMove&,bool replace);
    bool timing_uses(const std::set<DrawingId>&) const;
    bool assign_number(const Binding&,std::size_t frame,DrawingId);
    std::vector<FilmVersion> versions_;
    std::uint64_t version_revision_{};
    void repair_primary(DrawingId, FilmStage);
    void versions_changed();
    std::vector<Reference> manual_;
    std::map<DrawingId, std::vector<Reference>> local_;
    unsigned table_opacity_{100};
    std::optional<unsigned> original_opacity_;
    std::uint64_t light_revision_{};
    LightDisplay display_;
    struct LightPreview {
        LightDisplay before, preview;
    };
    std::optional<LightPreview> light_preview_;
    LightVersion stored_light_;
    bool restored_light_{};
    std::map<DrawingId,std::filesystem::path> light_paths() const;
    LightSnapshot capture_light(const std::map<DrawingId,std::filesystem::path>&,
                                bool selected_only = false) const;
    void load_light();
    void restore_light(const LightSnapshot&, std::map<std::string,DrawingId>);
    void track_original(std::optional<DrawingId>);
    std::optional<DrawingId> resolve_binding(const Binding&) const;
    Reference* find_reference(DrawingId, std::optional<ReferenceScope>);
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
    static Project
    create(int width, int height, double dpi, std::size_t count, bool drawing = true, OpenOptions = {});
    static Project from_animation(ImportedAnimation, OpenOptions = {});
    const std::filesystem::path& import_origin() const {return imported_from_;}
    static Project create_cut(const CutSpec&, OpenOptions = {});
    DrawingId add_drawing(ScoreBank, std::size_t track, std::size_t frame, std::string number, bool vector);
    std::vector<MissingExposure> missing_in(DrawingRange) const;
    std::future<NewDrawings> prepare_drawings(DrawingRange, const CutSpec&) const;
    std::size_t attach_drawings(NewDrawings);
    const std::string& cut_name() const { return cut_name_; }
    std::uint64_t mapping_revision() const { return mapping_generation_; }
    bool requires_package_copy()const;
    bool packed()const{return bool(package_);}
    bool working_cut() const { return working_cut_; }
    std::filesystem::path drawing_destination(DrawingId) const;
    void save_registrations();
    void save_mappings();
    // A delivery is detached unless requested as the first working save.
    // Capture on the editing thread, write the entire new directory off-thread.
    std::future<CutDelivery> publish_cut(const std::filesystem::path&,
                                         ScoreBank,
                                         bool working = false,
                                         std::optional<bool> minimum_width = {},
                                         std::optional<ColorProfile> profile = {}) const;
    // Export a detached subset of film folders. All sheet columns, keys and
    // assignment records survive, including those without a bundled drawing.
    std::future<CutDelivery> export_tracks(const std::filesystem::path&, ScoreBank, const FilmSelection&,
                                          std::optional<bool> minimum_width = {},
                                          std::optional<ColorProfile> profile = {}) const;
    void finish_cut(CutDelivery);
    static Project open(const std::filesystem::path&, OpenOptions = {}, std::stop_token = {});
    // Discovered project pictures are available to the subview without adding exposures.
    std::span<const std::filesystem::path> image_files() const { return image_files_; }
    bool has_sheet_view() const { return sheet_.has_value() || !sheet_images_.empty(); }
    std::span<const SheetImage> sheet_images() const { return sheet_images_; }
    std::span<const Drawing> drawings() const { return drawings_; }
    const Drawing& drawing(DrawingId) const;
    const Drawing& active() const { return drawing(active_); }
    DrawingId active_id() const { return active_; }
    bool editable() const { return active_ && !blank_ && !active().reference_only; }
    bool blank() const { return blank_; }
    void select_plane(std::size_t layer, std::size_t plane);
    std::optional<DrawingId> neighbor(DrawingId, int direction, bool wrap = false) const;
    std::optional<Placement> locate(DrawingId, ScoreBank preferred) const;
    bool current(DrawingKey) const;
    DrawingKey key(DrawingId id) const;
    MediaTimeline& media() { return media_; }
    const MediaTimeline& media() const { return media_; }
    const ProjectMetadata& metadata() const { return metadata_; }
    void save_profile(const std::filesystem::path&, const ColorProfile&);
    bool modified() const;
    void hide_drawing() { blank_ = true; }
    void activate(DrawingId);
    void step(int direction);
    ScoreDocument* sheet() { return sheet_ ? &*sheet_ : nullptr; }
    const ScoreDocument* sheet() const { return sheet_ ? &*sheet_ : nullptr; }
    const std::filesystem::path& sheet_path() const { return sheet_path_; }
    const std::filesystem::path& root() const { return root_; }
    NativePreferenceEncoding encoding() const { return options_.encoding; }
    std::optional<DrawingId> resolve(ScoreBank, std::size_t track, std::size_t frame) const;
    std::span<const DraftLane> draft_tracks() const {return drafts_;}
    std::size_t timeline_tracks() const;
    bool pending_relocations() const;
    bool draft_only(DrawingId) const;
    std::uint64_t timing_revision() const {return timing_revision_;}
    bool track_locked(ScoreBank,std::size_t row)const;
    bool sheet_locked() const {return sheet_ && sheet_->protection().sheet;}
    void lock_sheet(bool);
    void lock_track(ScoreBank,std::size_t row,bool);
    std::size_t add_draft(std::string name);
    // Append a lane if row == timeline_tracks(). An existing exposure is
    // never overwritten. Creating the film and its one-frame key is one edit.
    DrawingId new_draft(std::size_t row,std::size_t frame,std::string lane_name);
    void show_draft(std::size_t row,bool);
    void remove_draft(std::size_t row);
    bool set_draft(std::size_t row,std::size_t frame,DrawingId);
    bool mark_blank(ScoreBank,std::size_t row,std::size_t frame);
    bool cancel_exposure(ScoreBank,std::size_t row,std::size_t frame);
    std::optional<TimelineSpan> timeline_span(ScoreBank,TimelinePoint) const;
    TimelineMove plan_resize(ScoreBank,TimelinePoint,TimelineEdge,std::size_t frame) const;
    TimelineMove plan_move(ScoreBank,const std::set<TimelinePoint>&,TimelinePoint origin,TimelinePoint target,bool copy) const;
    bool move_films(const TimelineMove&,bool replace=false);
    bool replay_timing(bool redo);
    const FilmDisplay* display_at(ScoreBank,std::size_t track,std::size_t frame) const;
    std::optional<DrawingId> displayed(ScoreBank,std::size_t track,std::size_t frame) const;
    bool display_as(std::size_t track,std::size_t frame,FilmStage,DrawingId image=0,
                    std::string version={});
    bool clear_displays();
    std::uint64_t display_revision() const { check_displays(); return display_epoch_; }
    bool seek_display(ScoreBank,std::size_t track,std::size_t frame);
    ExposureReport exposure_report() const;
    std::optional<DrawingId>
    adjacent_exposure(ScoreBank, std::size_t track, std::size_t frame, int direction, bool wrap = false) const;
    std::vector<DrawingId>
    candidates(ScoreBank, std::size_t track, std::size_t frame, bool all_tracks = false) const;
    void map_exposure(ScoreBank, std::size_t track, std::size_t frame, DrawingId);
    std::optional<DrawingId> manual_mapping(ScoreBank, std::size_t track, std::size_t frame) const;
    bool unlinked(ScoreBank, std::size_t track, std::size_t frame) const;
    void clear_mapping(ScoreBank, std::size_t track, std::size_t frame);
    bool seek(ScoreBank, std::size_t track, std::size_t frame);
    void reference(std::span<const DrawingId> ids, ReferenceScope = ReferenceScope::Shared);
    // Gap is measured before removing the source. Crossing to the shared
    // list turns a sheet-driven row into a fixed, explicitly registered one.
    bool move_reference(DrawingId, ReferenceScope from, ReferenceScope to, std::size_t gap);
    void unreference(DrawingId, std::optional<ReferenceScope> scope = {});
    std::vector<Reference> references(ReferenceScope) const;
    bool set_reference_opacity(DrawingId, unsigned percent, std::optional<ReferenceScope> scope = {});
    bool set_reference_visible(DrawingId, bool visible, ReferenceScope);
    unsigned table_opacity() const {return table_opacity_;}
    bool table_opacity(unsigned);
    std::optional<Reference> reference_info(DrawingId,std::optional<ReferenceScope> scope={}) const;
    // Preflight all targets before publishing any member of a checked group.
    bool configure_references(std::span<const Reference>);
    bool configure_reference(const Reference&);
    bool replace_reference(DrawingId from,DrawingId to, ReferenceScope);
    void clear_references();
    std::uint64_t light_revision() const { return light_revision_; }
    bool place_exposure(ScoreBank, std::size_t track, std::size_t frame, DrawingId, std::string label = {});

    // Project images stay live. A frozen external image travels with the
    // project without granting filesystem access on the next workstation.
    std::span<const FilmVersion> film_versions() const { return versions_; }
    std::uint64_t version_revision() const { return version_revision_; }
    const FilmVersion* film_version(std::string_view id) const;
    const FilmVersion* main_version(DrawingId, FilmStage) const;
    std::string bind_film(DrawingId owner, DrawingId image, FilmStage);
    std::string bind_image(DrawingId owner, FilmStage, std::string name,
                           std::shared_ptr<const Bytes> cel);
    bool edit_version(FilmVersion);
    bool unbind_film(std::string_view id);
    DrawingId pin(Version, std::filesystem::path local_source = {});
    bool notify_version(DrawingId, Version);
    DrawingId update_pin(DrawingId);
    OriginalMatch original_at(std::size_t track, std::size_t frame) const;
    // Runtime preference for one original per drawing. Nullopt disables automatic
    // opacity on registration. It does not change the table-wide multiplier.
    void set_original_opacity(std::optional<unsigned> percent);
    void follow_original(bool);
    bool following() const { return follow_; }
    LightDisplay& light_display() { return display_; }
    const LightDisplay& light_display() const { return display_; }
    // Session-only preferences affect drawing and paging. File saves and
    // recovery checkpoints retain the supplied values for those fields.
    void preview_light_display(const LightDisplay& retained);
    LightVersion light_version() const;
    bool light_modified() const { return light_version()!=stored_light_; }
    void set_light_defaults(bool show_all,const std::set<int>& steps);
    std::vector<Reference> references_for(DrawingId owner) const;
    std::vector<Reference> paging_references(DrawingId owner, unsigned owner_opacity) const;
    std::vector<Reference> references() const;
    // Serialize publication per destination. Finish on the editing thread.
    std::future<WrittenDrawing>
    save_async(DrawingId, const std::filesystem::path&, std::optional<bool> minimum_line_width = {});
    bool finish_save(WrittenDrawing);
    void save(DrawingId, const std::filesystem::path&);
    std::future<void> export_png(DrawingId, const std::filesystem::path&) const;
    std::future<WrittenSheet> save_sheet_async(const std::filesystem::path&) const;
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
    void attach_production(const std::filesystem::path&);
    void export_assignment(const std::filesystem::path&,
                           std::size_t track,
                           std::size_t frame,
                           std::string_view id,
                           const std::optional<std::string>& assignee,
                           bool complete);
    bool stroke(DrawingKey,
                const StylosPenSettings&,
                std::uint64_t color,
                std::span<const VectorBrushStrokeSample>,
                const VectorBrushStrokeView& = {});
    bool erase(DrawingKey,
               const EraserSettings&,
               std::span<const VectorBrushStrokeSample>,
               const VectorEraserStrokeView& = {});
    bool bucket(DrawingKey, Point, Pixel, const FillSettings&, Rect* local_damage = nullptr,
                std::stop_token stop = {});
};
} // namespace retas::studio
