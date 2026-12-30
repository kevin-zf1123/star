#pragma once
#include "production_tools.hpp"
#include "print.hpp"
#include "versions.hpp"
#include "home.hpp"
#include "../process/memory.hpp"
#include "../project/mask_links.hpp"
#include "../project/pressure_ir.hpp"
#include "shadow_sync.hpp"
#include "free_transform.hpp"
#include "file_view.hpp"
#include "finish_export.hpp"
#include "movie_export.hpp"
#include "recording.hpp"
#include "edit_history.hpp"
#include "gallery_view.hpp"
#include "stage_view.hpp"
#include "retas/color_replace_transaction.hpp"
#include "../media/player.hpp"
#include "frame_store.hpp"
#include "brush_book.hpp"
#include "retas/brush/pressure.hpp"
#include "retas/brush/dga.hpp"
#include "retas/studio/session.hpp"
#include "retas/studio/stroke_queue.hpp"
#include "retas/studio/plugins.hpp"
#ifndef RETAS_MOBILE
#include "retas/studio/sdk.hpp"
#endif
#include "retas/studio/render.hpp"
#include <spiderui/tablet.hpp>
#include <spiderui/window.hpp>
#include "display.hpp"
#include "text.hpp"
#include "docking.hpp"
#include "liquid.hpp"
#include "cut_dialog.hpp"
#include "canvas_size.hpp"
#include "xsheet.hpp"
#include "input.hpp"
#include "size_steps.hpp"
#include "config_manager.hpp"
#include "retas/studio/motion.hpp"
#include "icons.hpp"
#include "../paths.hpp"
#include <array>
#include <future>
#include <deque>
#include <map>
#include <set>
#include <string_view>

namespace retas::studio {
namespace ui = spiderui;
ui::Rect fit(ui::Rect, float width, float height);
ui::Picture transparent_art(std::span<const PreviewPixel>, int width, int height);
enum class GlassPlacement { Panels, Overlays, Off };
enum class CursorShape : unsigned {
    ToolIcon,
    Hidden,
    Cross,
    Arrow,
    Dot,
    Pinpoint,
    Target,
    Size,
    SizeTool,
    SizeCross,
    SizeArrow,
    SizeDot,
    SizePinpoint,
    Tip,
    TipTool,
    TipCross,
    TipArrow,
    TipDot,
    TipPinpoint
};
struct CursorSettings {
    std::array<CursorShape, 7> shape{CursorShape::Arrow, CursorShape::Arrow,    CursorShape::Tip,     CursorShape::Size,
                                     CursorShape::Cross, CursorShape::ToolIcon, CursorShape::ToolIcon};
    unsigned direction{}, tiny{2}, dynamics{};
    bool hide_drawing{}, hover{}, platform{true};
    bool operator==(const CursorSettings&) const = default;
};
struct PenRate {
    bool active{};
    std::uint64_t id{}, first{}, last{}, count{}, widest{};
    std::uint64_t last_native{}, skipped{}, events{}, consumed{}, inserted{}, raw_packets{}, original{};
    std::uint64_t repeated{}, reversed{}, missing{};
    std::uint64_t native_samples{}, native_batches{};
    unsigned vendor{}, product{};
    double max_input_age{}, max_queue{}, max_stamp{}, max_submit{}, max_gap{}, max_drawable{};
    std::size_t presentations{};
    std::chrono::steady_clock::time_point first_present{}, last_present{};

    bool fullscreen{}, compact{}, focused{};
    std::size_t timers{};
    bool timed_delivery{}, vsync{};
    int stabilization{-1};
    float view_width{}, view_height{}, display_scale{};
    std::chrono::steady_clock::time_point press_time{}, ink_received{};
    std::size_t ink_frames{};
    double first_ink_ms{}, max_ink_ms{};

    double hz() const { return count > 1 && last > first ? double(count - 1) * 1e9 / double(last - first) : 0.; }
    double rate(std::uint64_t n) const {
        return !missing && !reversed && n > 1 && last > first ? double(n - 1) * 1e9 / double(last - first) : 0.;
    }
    double event_hz() const { return rate(events); }
    double native_hz() const { return rate(native_samples); }
    double batch_hz() const { return rate(native_batches); }
    double frame_hz() const {
        return presentations > 1 && last_present > first_present
                   ? (presentations - 1) / std::chrono::duration<double>(last_present - first_present).count()
                   : 0.;
    }
    void sample(const ui::Event&);
    std::string describe() const;
};
struct LightOptions {
    unsigned neighbors{1}, initial{40}, decrease{10};
    bool clear{}, automatic{true}, see_through{}, quality{}, original{}, multiply{true}, through_on_flip{};
    std::optional<unsigned> original_opacity() const { return automatic ? std::optional(initial) : std::nullopt; }
    bool operator==(const LightOptions&) const = default;
};
struct LightEditor {
    LightOptions options;
    std::array<std::string, 3> fields;
    std::string error;
};
namespace plane_pick {
struct Query;
}
struct HoverOptions {
    static constexpr unsigned default_diameter = 5;
    unsigned scope{}, diameter{default_diameter};
    bool nearest{}, light{true}, omit_self{};
    bool omit_draft{}, omit_locked{}, omit_text{}, omit_paper{true}, omit_balloons{};
    bool operator==(const HoverOptions&) const = default;
};
struct InbetweenRatios {
    static constexpr std::size_t limit = 64;
    std::vector<std::string> values{"1/3", "1/2", "2/3", "1/4", "3/4", "1/5", "2/5", "3/5",
                                    "4/5", "1/6", "5/6", "1/8", "3/8", "5/8", "7/8"};
    static std::optional<std::string> canonical(std::string_view);
};
struct WorkspaceAppearance {
    enum class Sheet { Follow, Light, Dark, Custom };
    Sheet sheet{Sheet::Follow};
    unsigned paper{0xfff8e8};
    std::string background, name;
    unsigned opacity{100};
    bool system_theme{}, lock_orientation{};
    static constexpr auto dark_material = ui::design::glass(ui::Theme::Dark);
    static constexpr auto light_material = ui::design::glass(ui::Theme::Light);
    std::array<unsigned, 2> glass_rgb{dark_material.rgb, light_material.rgb};
    std::array<unsigned, 2> glass_alpha{dark_material.opacity, light_material.opacity};
    ui::Color glass_tint(ui::Theme theme) const {
        auto i = unsigned(theme == ui::Theme::Light);
        return ui::Color::rgb(glass_rgb[i], glass_alpha[i] / 100.f);
    }
    unsigned crop_x{500}, crop_y{500}, crop_zoom{100}, blur{}, overlay{}, overlay_opacity{};
    unsigned film_size{100}, layer_size{100}, timeline_size{100}, gallery_size{100};
    bool crop_film{}, crop_timeline{}, crop_layers{}, crop_gallery{};
    ui::Rect placement(ui::Rect target, const ui::Image&) const;
    bool operator==(const WorkspaceAppearance&) const = default;
    static bool managed_image(std::string_view);
};
enum class SettingsArea {
    Environment,
    Input,
    Compact,
    Pager,
    Light,
    Pressure,
    Movie,
    Print,
    Finish,
    Motion,
    Timeline,
    Color,
    Brush,
    Extensions,
    ToolOptions
};
enum class SettingsChoice { Save, Session, Discard };
struct Preferences {
    WorkspaceAppearance appearance;
    PluginPreferences plugin_preferences;
    std::vector<unsigned> default_planes{0xff0000, 0x00ff00, 0x0000ff, 0xffff00, 0xff00ff};
    std::vector<unsigned> trace_palette{0xff0000, 0x00ff00, 0x0000ff, 0xffff00, 0xff00ff, 0x00ffff, 0x008000};
    std::string language{"zh-Hans"};
    DockSnap snap{DockSnap::Deliberate};
    GlassPlacement placement{GlassPlacement::Panels};
    CursorSettings cursors;
    std::map<ui::TabletModel, brush::PressureCurve> pressure_curves, tilt_curves;
    std::map<ui::TabletModel, unsigned> eraser_buttons;
    const brush::PressureCurve& response(unsigned vendor, bool tilt = false, unsigned product = 0) const;
    ui::Point tilt(unsigned vendor, float x, float y, unsigned product = 0) const;
    unsigned side_eraser(ui::TabletModel) const;
    bool bridge_drag_gaps{true};
    bool exponential_size{};
    double brush_size_base{1.20};
    PressureIRSettings ir_settings, ir_default;
    void save_ir(const fs::path&) const;
    bool trackpad_pan{true}, trackpad_rotate{true}, trackpad_zoom{true}, trackpad_swipe{true};
    bool all_tracks{true}, timeline_thumbnails{true};
    bool timeline_edits{}, timeline_solo{};
    unsigned background_opacity{100};
    LightOptions table;
    HoverOptions hover;
    LiquidSettings liquid;
    ui::Glass glass = [] {
        ui::Glass result;
        result.frost = 2.5f;
        result.dispersion = .128f;
        result.caustic = 0;
        result.bevel = 16;
        return result;
    }();
    bool suggest_mapping{true};
    bool reopen{true}, write_back{true};
    unsigned autosave_seconds{60};
    bool every_step{};
    bool auto_enabled() const { return every_step || autosave_seconds != 0; }

    bool normalize_sut_multiply{};
    fs::path csp_tools, csp_materials;
    bool implicit_canvas{};
    bool physical_width{}, live_antialias{true}, auto_shadow{true}, canvas_antialias{true};
    std::string shadow_tool{"BKT "};
    bool paper_guides{true};
    HistoryOptions history;
    ReferenceControls reference_controls;
    PaperAlignment paper_alignment;
    std::size_t modifier_scope{1};  // Open on the current tool until another scope is chosen.
    fs::path backup_folder;
    // Stylos VecselectType, point clipping or whole intersecting/contained lines.
    unsigned line_selection{0x321};
    MoviePreferences video_export;
    finish::Options finish_export;
    std::vector<unsigned> trace_colors;
    CachePolicy cache_policy;
    bool film_cache{true};
    bool gpu_exposures{true};
    bool motion_shadow{true}, motion_playhead{true};
    unsigned exposure_cache{2};  // 0 on demand, 1 nearby exposures, 2 playback range
    NumberingOrder numbering{NumberingOrder::Appearance};
    bool four_point{}, drag_align{true}, skip_align_preview{};
    bool direct_half{};
    InbetweenRatios inbetween;
    unsigned extra_onions{3};
    std::set<int> onion_steps{-1, 1};
    bool slide_fill{true}, fill_over{};
    BucketFillSettings bucket;
    print::Settings page;
    bool store_references{};
    bool keep_all_previews{};
    std::optional<bool> saved_minimum_width;
    bool light{}, vertical{}, vsync{true};
    // A save from another panel must leave these groups at their last
    // durable values. Each snapshot only owns plain settings, never a chain.
    std::map<SettingsArea, std::shared_ptr<const Preferences>> held;
    void protect(SettingsArea, const Preferences&);
    void restore(SettingsArea, const Preferences&);
    bool same_environment(const Preferences&) const;
    bool same_compact(const Preferences&) const;
    bool same_tool_options(const Preferences&) const;
    void save_colors(const fs::path&) const;
    static Preferences read(const fs::path&);
    void save(const fs::path&) const;
    static void adopt_previous(const fs::path& target);
    static fs::path default_path();
};
struct Options {
    fs::path worker, project, plugins, capture, settings, input, brushes;
    bool discovered_plugins{};
    ProjectFiles::Recycle recycle{};
    bool compact{};
    int width{1280}, height{828};
    bool explicit_window_size{};
    std::string activate, language;
    unsigned plugin_grants{};
#ifndef RETAS_MOBILE
    sdk::EndpointOptions sdk_endpoint;
#endif
    bool startup_check{}, compatibility{}, cpu_exposures{}, settings_unavailable{};
    bool trace_input{};
    unsigned check_playback{};
    bool vertical{}, light{}, demo{}, vulkan{}, no_vsync{}, trusted_plugin{}, inspect{};
    OpenOptions open;
    StylosInputPlatform platform{desktop_input_platform};
    unsigned threads{};
    std::optional<std::uint64_t> cache_bytes;
};
std::string tool_name(Tool);
std::vector<std::string> area_blend_names();
std::string exposure_marker(const ScoreCell&, NativePreferenceEncoding);
ui::Picture picture(std::span<const PreviewPixel>, int, int, std::optional<PreviewPixel> background, int x = 0,
                    int y = 0);
std::optional<PreviewPixel> paper_background(const Project&, std::optional<PreviewPixel> layer = {});
Project example_cut();
struct RenderedArea {
    Rect area;
    ui::Picture image;
};
struct Cached {
    DrawingKey key;
    std::vector<PreviewPixel> pixels;
    // Keep a cel's own paper distinct from the timeline paper, which can
    // change independently or be previewed while dragging the opacity slider.
    std::optional<PreviewPixel> layer_paper;
    ui::Picture picture, thumb, detail;
    std::map<std::pair<bool, unsigned>, ui::Picture> sizes;
    void set_thumbnail(Thumbnail&);
    std::size_t thumbnail_bytes() const;
    ui::Picture hint;
    std::optional<DrawingKey> hint_key;
    // Newly committed regions stay visible while a full render is in flight.
    DrawingKey updated_key{};
    std::vector<RenderedArea> updates;
    std::uint64_t used{}, thumb_used{};
    std::string error;
    std::uint64_t bytes() const {
        std::uint64_t n = (picture ? picture->rgba.size() : 0) + pixels.size() * sizeof(PreviewPixel);
        for (const auto& part : updates)
            n += part.image->rgba.size();
        return n;
    }
};
struct PreviewUsage {
    std::size_t full{}, thumbnails{}, errors{};
    std::uint64_t full_bytes{}, thumbnail_bytes{}, sparse_bytes{};
    bool operator==(const PreviewUsage&) const = default;
};
struct Inspection {
    DrawingKey drawing;
    std::uint64_t layer{}, plane{};
    std::vector<brush::NativeStroke> lines;
    std::size_t stroke{}, span{}, width{};
    std::string error;
    enum class Handle { Start, End, Control, Translate, Action };
    struct Drag {
        Handle handle;
        ContinuousViewPoint down;
        brush::NativeStroke original;
        PointEdit change;
        double initial{};
    };
    std::optional<Drag> drag;
    const brush::NativeSpan* segment() const;
};
struct PressureDraft {
    struct Test {
        Project paper;
        std::unique_ptr<StrokeQueue::Contact> contact;
        ui::Picture picture;
        Rect region;
    };
    unsigned eraser_buttons{};
    brush::PressureCapture capture;
    brush::PressureCurve curve;
    std::optional<std::size_t> node;
    double raw{}, mapped{};
    std::string notice;
    bool dragging{}, pen_down{}, curve_changed{}, binding_changed{};
    std::vector<double> samples;
    std::deque<Test> tests;
};
struct PressureEditor : PressureDraft {
    bool return_to_preferences{}, tilt{}, automatic{true};
    unsigned mode{};
    ui::TabletModel model{};
    std::string signal;
    std::map<ui::TabletModel, PressureDraft> drafts;
    std::vector<ui::TabletModel> choices;
};
// A session owns the mutable cut and jobs that publish into it. Focusing a
// different view never redirects an outstanding completion to another cut.
// The unobstructed rectangle is sampled on explicit fit. Later changes to
// docks and toolbars only change the hit area, never the paper transform.
struct CanvasFrame {
    ui::Rect window{}, fit_area{};
    int turns{};
    ui::Rect mapped(ui::Rect surface, int orientation) const;
};
struct PaperPlacement {
    ui::Rect paper;
    ui::Affine transform;
    double fit_scale{};
};
PaperPlacement place_paper(ui::Rect, int width, int height, double zoom, ui::Point pan, double angle, bool flip_x,
                           bool flip_y, int turns);
struct ProjectSession {
    std::shared_ptr<recording::Session> recording;
    std::map<DrawingId, ArtChecks> art_checks;
    const ArtChecks& checked_art() const;
    bool whole_transform{};
    VersionSession revisions;
    FileView file_view;
    std::deque<CelImport> cel_imports;
    std::future<ImportedFilm> reading_cel;
    CutWindow cut;
    std::map<ui::Id, BrowserView> browsers;
    SheetView xview;
    ColorProfile profile;
    std::optional<ColorProfile> temporary_color;
    const ColorProfile& stored_profile() const { return temporary_color ? *temporary_color : profile; }
    void save_color_settings(const ColorProfile&);
    std::uint64_t media_selection{};
    std::optional<DrawingId> subview;
    double angle{};
    bool flip_x{}, flip_y{};
    std::size_t range_begin{}, range_end{};
    bool loop_motion{true};
    using TimelineCell = std::pair<std::size_t, std::size_t>;
    std::set<TimelineCell> timeline_selection;
    std::optional<TimelineCell> timeline_anchor;
    std::optional<std::size_t> draft_row;
    std::size_t timeline_row() const {
        if (draft_row && project.sheet() && *draft_row >= project.sheet()->data().derived_layers.size() &&
            *draft_row < project.timeline_tracks())
            return *draft_row;
        return track;
    }
    struct ReadyMotion {
        MotionFrames clip;
        std::vector<FrameToken> keys;
    };
    struct ExposureScope : PlaybackLayers {
        std::uint64_t project{}, sheet{}, mapping{}, display{};
        std::size_t first{}, last{};
        ThumbnailRequest bounds;
        bool operator==(const ExposureScope&) const = default;
    };
    std::optional<ExposureScope> exposure_request;
    std::shared_ptr<std::atomic_size_t> motion_reused;
    bool background_paused{};
    std::size_t exposure_hits{};
    std::string exposure_error, save_error, task_summary;
    std::vector<DrawingKey> queued_sources;
    std::size_t saved_drawings{};
    struct WorkGrid {
        std::optional<Production> source;
        std::uint64_t revision{};
        AssignmentGrid grid;
        std::uint64_t mappings{};
        std::size_t drawing_count{};
        std::map<DrawingId, std::size_t> by_film;
    };
    mutable WorkGrid progress;
    std::future<WrittenProduction> work_job;
#ifndef RETAS_MOBILE
    std::shared_ptr<sdk::Session> sdk_session;
#endif
    std::string work_notice;
    ui::Id work_view{};
    std::optional<ReadyMotion> warmed;
    struct CanvasExposure {
        std::size_t frame{};
        FrameToken key;
        MotionExposure layers;
        ui::Picture image;
    };
    std::optional<CanvasExposure> canvas_exposure;
    // A single-exposure refill publishes into the existing playback store
    // and returns no replacement for the already active frame map.
    std::future<std::optional<ReadyMotion>> warming;
    std::stop_source motion_cancel;
    std::shared_ptr<std::atomic_size_t> motion_ready;
    std::size_t motion_total{};
    int preload_direction{1};
    std::optional<std::tuple<std::uint64_t, std::uint64_t, ScoreBank, std::size_t, std::size_t>> preloaded_at;
    Project project;
    struct Saving {
        std::future<WrittenDrawing> job;
        fs::path path;
        bool pending{};
    };
    struct SessionVersion {
        DrawingId active{};
        std::vector<DrawingKey> drawings;
        std::uint64_t sheet{}, mapping{}, serial{}, media{};
        TimelineRevision timelines;
        LightVersion light;
        SessionView view;
        bool operator==(const SessionVersion&) const = default;
    };
    struct AutoSave {
        std::shared_ptr<RestoredSession> restoring;
        std::future<Checkpoint> job;
        std::future<MediaWrite> media;
        std::future<WrittenSheet> score;
        SessionVersion captured;
        Clock::time_point due{};
        struct ObservedEdit {
            DrawingKey drawing;
            std::uint64_t sheet{}, mapping{}, media{}, light{};
            std::uint64_t timing{};
            bool operator==(const ObservedEdit&) const = default;
        };
        std::optional<ObservedEdit> observed;
        bool check_edit{true};
        bool quit{}, discard{}, again{}, manual_sheet{}, suspended{};
    } autosave;
    bool group_saving{};
    MaskSync masks;
    ShadowSync shadows;
    bool writing() const { return masks.busy() || shadows.busy() || !shadows.saves.empty() || writing_files(); }
    bool writing_files() const {
        return !cel_imports.empty() || revisions.inserting.valid() || file_view.writing.valid() || group_saving ||
               !saving.empty() || autosave.job.valid() || autosave.score.valid() || autosave.media.valid() ||
               work_job.valid();
    }
    std::map<DrawingId, Saving> saving;
    std::deque<std::pair<DrawingId, fs::path>> save_batch;
    // A batch with unchanged timing still has to flush CF06 and exposure bindings.
    std::optional<fs::path> batch_sheet;
    struct ReferenceUpdate {
        DrawingId id{};
        fs::path path;
        Version snapshot;
        std::string error;
    };
    std::future<std::vector<ReferenceUpdate>> checking;
    std::uint64_t project_serial{}, checking_serial{};
    std::size_t reference_start{};
    std::future<void> exporting;
    std::map<DrawingId, Cached> cache;
    std::map<DrawingId, RenderKey> requested;
    std::set<DrawingId> prepared;
    bool visible_previews_dirty{true};
    ScoreBank bank{ScoreBank::Derived};
    bool both_banks{};
    std::map<std::size_t, StageDisplay> stage_display;
    std::uint64_t stage_epoch{};
    std::vector<DrawingId> selection;
    bool film_multiple{};
    std::set<DrawingId> closed_tabs;
    ReferenceScope selected_light{ReferenceScope::Drawing};
    bool all_opacity{};
    using LightKey = std::pair<ReferenceScope, ReferenceKey>;
    std::set<LightKey> checked_lights;
    std::optional<LightKey> light_anchor;
    DrawingId checked_owner{};
    ReferenceKey reference_to_move{};
    double zoom{1};
    double last_fit_scale{};
    CanvasFrame main_frame;
    std::size_t track{}, frame{};
    ui::Point pan{};
    bool unbound{};
    // Per-project editing preferences. The authored sheet and motion
    // presets are independent of this overlay.
    std::optional<TrackMix> track_mix;
    PlaybackSlots playback;
    MotionSelection motion_selection;
    std::optional<PlaybackSettings> temporary_playback;
    void set_playback_settings(const PlaybackSettings&);
    std::map<ui::Id, WorkFilter> assignment_filters;
    std::string last_notice;
    std::string recovery_key;
    bool placeholder{};
    void enqueue_save(DrawingId, fs::path, std::optional<bool>);
    void prepare_batch(const fs::path&, std::optional<bool>);
    void advance_batch(std::optional<bool>);
    std::vector<DrawingId> poll_saved(std::optional<bool>);
    void poll_media_save(std::optional<bool>);
    void poll_sheet(std::optional<bool>);
    enum class Recovery { None, Pending, Writing, Local, Failed };
    Recovery recovery{};
    fs::path save_target;
    enum class SaveWarning { Closed, Options, Confirm };
    SaveWarning save_warning{};
    void clear_write_error();
    void fail_saves(const std::exception&, const fs::path& file = {});
    void checkpoint_notice(const Checkpoint&);
    std::string recovery_notice() const;
    fs::path write_destination() const;

    std::shared_ptr<const Thumbnail> spider_thumbnail() const;
    SessionView session_view() const;
    bool busy() const {
        return writing() || cut.job.valid() || cut.save_again || !save_batch.empty() || batch_sheet ||
               xview.adding.valid() || exporting.valid();
    }
};
struct DocumentPosition {
    std::uint64_t serial{};
    DrawingId drawing{};
    std::size_t track{}, frame{}, first_track{}, first_frame{};
    ScoreBank bank{ScoreBank::Derived};
    bool sheet{}, unbound{}, hidden{}, flip_x{}, flip_y{};
    double zoom{1}, angle{}, last_fit{};
    ui::Point pan{};
    SheetAddress anchor{};
    std::string entry;
    bool files{};
    fs::path folder;
    fs::path file_selection;
    std::shared_ptr<const FileView::Entries> file_rows;
    float file_scroll{};
    bool from_sheet{};
    SheetDisplay display{SheetDisplay::Grid};
    SheetReader reader;
    FilePosition other_files;
    bool split_files{}, right_files{}, other_visited{};
    std::set<fs::path> file_marks;
    fs::path file_anchor;
    std::shared_ptr<void> folder_access;
    CanvasFrame main_frame;
};
enum class CanvasTarget { Current, Main, Floating };
struct App : ProjectSession {
    EditHistory edits;
    std::shared_ptr<EditObservers> observers;
    void configure_history();
    void observe_edits();
    void reset_history_observers();
    void remember_preferences(const Preferences&, SettingsArea, SettingsChoice);
    std::function<void()> environment_checkpoint(SettingsChoice);
    bool tool_history_dirty{};
    std::function<void()> input_checkpoint(EditKind, bool persist);
    void history_settings(ui::Rect);
    bool can_replay(bool redo) const;
    bool replay_edit(bool redo);
    bool file_mode_available() const;
    FileView home_files;
    bool return_to_browser{};
    std::vector<fs::path> protected_files() const;
    fs::path browser_root() const;
    void choose_browser_folder(bool right);
    void open_from_browser(fs::path, CanvasTarget target = CanvasTarget::Current);
    void update_local_panes(std::span<const ProjectFiles::Item>);
    DrawingId number_target() const;
    void show_files(bool open = true);
    void browse_folder(fs::path);
    void browse_pane(bool right, fs::path);
    void split_files(bool split);
    void capture_file_scrolls();
    void confirm_file_item(ProjectFiles::Action);
    void move_file_item(bool right, const ProjectFiles::Entry&, FileTarget, bool copy = false);
    void rename_files();
    void rename_editor(ui::Rect);
    std::optional<FileView::Rename> export_rename;
    void edit_export_names();
    void apply_rename();
    FileView::Rename* pending_rename();
    std::optional<FileTarget> file_target(ui::Point, ui::Id);
    void file_pane(ui::Rect, bool right, float top);
    void open_file_item(const fs::path&, CanvasTarget target = CanvasTarget::Main);
    void import_file_item(fs::path, fs::path, std::shared_ptr<void> lease = {});
    bool accept_file_drop(const ui::DroppedFile&);
    std::map<ui::Id, std::function<std::optional<CelLanding>(ui::Point)>> cel_targets;
    std::optional<CelLanding> cel_hover;
    ui::Id hover_cel_rows{};
    bool browsing_clip() const;
    void clip_workspace(ui::Rect);
    void import_cel(std::uint64_t serial, CelDestination, fs::path, std::shared_ptr<void>);
    void poll_cel_imports();
    bool accept_cel_drop(const ui::DroppedFile&);
    void poll_file_views();
    void file_workspace(ui::Rect);
    void file_editor(ui::Rect);
    void edit_film_number(DrawingId);
    void confirm_file_edit(DrawingId next = 0);
    bool file_keys(const ui::Event&);
    MovieQueue movies;
    std::shared_ptr<recording::Writer> record_writer;
    void attach_recording(ProjectSession&);
    void poll_recording();
    ui::MenuItem recording_menu() const;
    void recording_action(std::string_view);
    void export_recording(fs::path);
    MovieDialog movie_dialog;
    void open_movie(bool settings = false, bool from_playback = false, std::optional<media::MovieFormat> preset = {});
    void export_movie();
    void movie_panel(ui::Rect);
    void poll_movies();
    void movie_status(ui::Id parent, ui::Rect area);
    finish::Dialog finishing;
    finish::Job finish_job;
    std::array<finish::Page, 2> finish_pictures;
    double finish_zoom{1};
    ui::Point finish_pan{};
    void set_finish_view(double zoom, ui::Point pan);
    void poll_finish_detail();
    void zoom_finish(ui::Rect, double, ui::Point, ui::Point, double, ui::Point);
    bool touch_finish(const ui::TouchGesture&);
    void open_finish();
    void start_finish();
    void finish_panel(ui::Rect);
    void finish_status(ui::Id, ui::Rect);
    void poll_finish();
    Home home;
    void show_home();
    void continue_project();
    void home_page(ui::Rect);
    unsigned diagnostic_frames{};
    bool diagnostic_image{}, diagnostic_exposure{}, diagnostic_complete{};
    void remember_recent(bool update_identity = false);
    void saved_artwork(ProjectSession&, const fs::path&);
    void saved_checkpoint(ProjectSession&, const Checkpoint&);
    void open_recent(const fs::path&);
    void poll_recent();
    void locate_manually(const fs::path&, bool directory);
    ui::MenuItem recent_menu() const;
    float menu_width();
    void menu_bar(ui::Rect, std::vector<ui::MenuItem>);
    void command_menu(ui::Id, std::vector<ui::MenuItem>);
    std::future<void> retiring;
    std::uint64_t last_use{};
    std::map<std::uint64_t, ProjectSession> parked;
    std::map<ui::Id, DocumentPosition> documents;
    std::map<ui::Id, ui::Id> passive_documents;
    std::map<ui::Id, std::array<ui::Id, 3>> document_switches;
    std::future<GroupCheckpoint> group_job;
    bool group_quit{}, group_again{}, group_discard{};
    std::uint64_t saved_active{};
    std::map<std::uint64_t, SessionVersion> saved_group;
    void poll_group();
    void restore_projects(RestoredSession&);
    void add_windows(SessionView&, std::uint64_t) const;
    std::map<std::uint64_t, SessionVersion> group_version() const;
    bool checkpoint_group(bool force, bool quit, bool discard);
    std::uint64_t next_serial{};
    ui::Id active_view{}, document_parent{};
    ui::Id linked_view{}, previous_linked{};
    bool in_panel_context{};
    std::set<ui::Id> linked_widgets;
    bool independent_view(ui::Id) const;
    void set_independent_view(ui::Id, bool);
    void with_panel_document(const std::function<void()>&);
    void follow_document(ui::Id);
    ui::Point document_origin{};
    void open_project(Project);
    bool focus_existing(const fs::path&, CanvasTarget);
    void prepare_canvas(CanvasTarget);
    void open_canvas(BrowserItem, CanvasTarget, std::shared_ptr<void> lease = {});
    void canvas_menu(std::vector<ui::MenuItem>&) const;
    void open_subview(ui::Id view, const BrowserItem&, CanvasTarget);
    bool double_open(ui::Id view, const BrowserItem&, const ui::Event&, bool native);
    std::optional<BrowserItem> subview_item(ui::Id view, DrawingId drawing = 0) const;
    struct SubviewTap {
        ui::Id view{};
        ui::Point position{};
        ui::Device device{};
        BrowserItem item;
        Clock::time_point time;
    };
    std::optional<SubviewTap> subview_tap;
    void focus_project(std::uint64_t);
    void focus_document(ui::Id);
    void new_document(bool detach = false);
    void dock_document(ui::Id, ui::Id before = 0);
    void detach_document(ui::Id, std::optional<ui::Point> where = {});
    void close_document_view(ui::Id);
    void main_document_tabs(ui::Rect);
    void document_icons(ui::Id view, ui::Id parent, ui::Rect, bool active);
    std::map<ui::Id, ui::Id> main_tab_buttons;
    void document_view(ui::Id, ui::Rect, ui::Id parent = 0);
    void document_header(ui::Id, ui::Rect);
    void passive_document(ui::Id, ui::Rect);
    DocumentPosition live_position() const;
    void remember_document();
    void apply_document(DocumentPosition);
    void reset_document_ui();
    void park_current();
    void service_parked();
    bool receive_parked(Result&);
    bool has_background_writes() const;
    void close_session();
    void reconcile_documents();
    std::string project_label(const ProjectSession&) const;
    ProjectSession* session(std::uint64_t);
    Options opts;
    Preferences preferences_;
    // Session-only choices must not leak into an unrelated preference save.
    WorkspaceAppearance appearance;
    struct BackgroundImage {
        ui::Picture image;
        Bytes png;
        std::string name;
    } wallpaper;
    struct BackdropEdit {
        WorkspaceAppearance before;
        std::optional<ui::Point> drag;
        ui::Point start;
        std::optional<std::string> hex;
    };
    std::optional<BackdropEdit> backdrop_edit;
    struct BlurImage {
        ui::Picture original, result;
        unsigned radius{};
    } blurred;
    std::future<BlurImage> background_blur;
    void edit_backdrop(ui::Rect);
    void finish_backdrop(bool keep);
    void poll_blur();
    void poll_display();
    float display_details(ui::Id, float y, float width);
    std::array<std::optional<std::string>, 2> glass_edit;
    struct WorkClock {
        std::uint64_t project{};
        Clock::time_point last{};
        std::int64_t activity(std::uint64_t owner, Clock::time_point now);
    } work_clock;
    std::string work_duration() const;
    std::optional<int> orientation_start;
    int orientation_turns{};
    void canvas_orientation(std::optional<int> quarter);
    struct EnvironmentEdit {
        Preferences before;
        WorkspaceAppearance appearance;
        BackgroundImage wallpaper;
        std::string background_error;
        ui::Theme theme;
        ui::Glass glass;
        bool vertical{}, vsync{};
        std::optional<StudioLayout> layout;
    };
    std::optional<EnvironmentEdit> environment_edit, temporary_environment;
    std::optional<Preferences> compact_edit;
    std::optional<std::pair<std::uint64_t, DrawingId>> temporary_plate;
    struct ExitPrompt {
        SettingsArea area;
        std::function<void(SettingsChoice)> choose;
        bool allow_save;
    };
    std::optional<ExitPrompt> settings_prompt;
    std::shared_ptr<config::Manager> configuration;
    void open_configuration(config::Origin);
    void apply_live_preferences(Preferences);
    static BackgroundImage background_image(ui::Picture, std::string);
    void publish_preferences(Preferences&, const BackgroundImage&);
    void discard_background(const std::string& name) const;
    std::set<SettingsArea> temporary_settings;
    std::string settings_notice;
    void settings_modal(ui::Widget, ui::Id close, std::function<void()>, ui::Rect control = {});
    void dismiss_settings();
    void request_settings_exit(SettingsArea, bool changed, std::function<void(SettingsChoice)>, bool save = true);
    void settings_overlay(ui::Rect);
    void apply_preferences(SettingsArea, Preferences, SettingsChoice);
    void begin_environment();
    bool environment_changed() const;
    void restore_environment(const EnvironmentEdit&);
    bool finish_environment(SettingsChoice);
    void exit_environment(std::function<void()> after = {});
    bool performance_changed() const;
    std::future<BackgroundImage> background_job;
    std::string background_error;
    std::optional<std::string> paper_edit;
    void load_background(fs::path, bool restoring = false, std::shared_ptr<void> lease = {});
    void poll_background();
    void paint_background(ui::Painter&, ui::Rect, float strength = 1.f) const;
    void save_display_preferences();
    static bool valid_paper_color(std::string_view);
    bool valid_sheet_color();
    ui::Theme sheet_theme() const;
    ui::Palette sheet_colors() const;
    float workspace_appearance_controls(ui::Id, float y, float width);
    void cut_page(CutPage);
    void film_picker(ui::Rect);
    void film_filter(ui::Id, ui::Rect);
    void cut_dialog(ui::Rect);
    void cut_preset_controls(ui::Id parent, float width);
    void cut_preset_target(ui::Id parent, float width);
    void edit_cut_preset();
    void cut_preset_panel(ui::Rect);
    void load_cut_preset(const std::filesystem::path&, bool local);
    void write_cut_preset(bool external);
    void poll_cut_preset();
    void single_paper_controls(ui::Id parent, float width);
    void choose_cut_parent();
    void publish_cut();
    void save_clip(const fs::path&, bool working, bool replace = false);
    void save_spider(const fs::path&, bool replace = false);
    void timeline_picker(ui::Id, ui::Id, ui::Rect);
    std::string frame_rate_text() const;
    void select_timeline(std::size_t, bool added = false);
    void finish_publish();
    struct ChosenColor {
        std::uint64_t session{};
        unsigned before{}, value{};
        float hue{};
        bool artwork{};
        std::string text;
        std::function<void(unsigned)> apply;
    };
    std::shared_ptr<ChosenColor> choosing_color;
    void choose_color(unsigned value, bool artwork, std::function<void(unsigned)>);
    void color_button(ui::Id, ui::Id, ui::Rect, unsigned, bool artwork, std::function<void(unsigned)>,
                      bool enabled = true);
    void color_chooser(ui::Rect);
    void plane_color_picker(ui::Rect);
    void trace_planes(ui::Rect);
    void setup_trace_planes(Layer&);
    void pick_planes(std::span<const ToolPoint>, const ProcessSettings&);
    void paper_action_dialog(ui::Rect);
    void type_at(ui::Point, bool edit_existing = false);
    void apply_paper_action();
    void layer_dialog(ui::Rect);
    struct FilterEditor;
    std::shared_ptr<FilterEditor> filter_editor;
    std::future<void> filter_task;
    std::uint64_t filter_group() const;
    bool can_filter(std::size_t, std::uint64_t group = 0) const;
    ui::MenuItem filter_menu(bool enabled) const;
    void open_filters(std::size_t, ui::Rect = {}, ui::Id surface = 0, std::optional<fx::Op> op = {},
                      bool adjustment = false, std::uint64_t group = 0);
    void update_filter_preview(bool prepare = false);
    void filter_panel(ui::Rect);
    void filter_scroll();
    void poll_filters();
    void close_filters(bool accept);
    ui::Picture filter_picture(DrawingId) const;
    static bool delete_available(const Document&, bool plane);
    static bool can_add_plane(const Document&);
    void begin_plane(const Layer&);
    static bool plane_properties_available(const Document&);
    void layer_command(std::string_view command);
    void choose_shadow_tool();
    std::string layer_title(std::size_t) const;
    std::string plane_title(std::size_t, std::size_t) const;
    void close_cut();
    void toggle_sheet();
    void sheet_workspace(ui::Rect);
    void sheet_fill_dialog(ui::Rect);
    bool can_edit_track(std::optional<MotionTrack> = {}) const;
    void edit_track_name(std::optional<MotionTrack> = {}, ui::Id panel = 0, std::string_view group = {});
    void track_name_dialog(ui::Rect);
    void show_cue(CuePage page = CuePage::Dialogue, std::optional<std::size_t> item = {}, bool create = false);
    void edit_cue(bool erase = false);
    void cue_dialog(ui::Rect);
    void motion_cues(ui::Painter&, ui::Rect, std::size_t);
    void cue_columns(ui::Painter&, ui::Rect, float step, std::size_t first, std::size_t count);
    void sheet_fill(FillMode);
    void apply_fill();
    void sheet_grid(ui::Id, ui::Rect);
    void focus_cell(SheetAddress, bool extend = false, bool reveal = true);
    void edit_cells(Mark);
    void sheet_history(bool redo);
    void sheet_clipboard(std::string_view);
    void finish_new_drawings();
    bool sheet_key(const ui::Event&);
    std::map<DrawingId, SnapGuide> guides;
    bool ruler_visible(const SnapGuide&) const;
    std::map<DrawingId, ToolPoint> clone_origins;
    bool guide_contact{};
    std::optional<ToolPoint> guide_start;
    std::map<DrawingId, ToolPoint> clone_anchors;
    std::string ramp_key;
    std::size_t ramp_stop{};
    void gradient_options(const std::string& key, float width, float& y);
    Tool routing_controls(Tool, float width, float& y, ui::Id draft_parent = 0);
    void tool_manager(ui::Id, ui::Rect);
    void open_tool_manager();
    void process_options(Tool group, float width, float& y);
    void area_adjustments(const Subtool&, float, float&);
    bool shape_input(Tool) const;
    void process_trace(std::vector<ToolPoint>, Tool, const ProcessSettings&);
    ProcessSettings process_for(Tool) const;
    bool process_helper(Document&, Tool);
    void paint_guide(ui::Painter&);
    void snap_packet(VectorBrushStrokeSample&, bool down) const;
    LiquidUI liquid;
    void set_compact(bool, bool animate = false);
    bool workspace_swipe(const ui::Event&);
    bool edge_contact(const ui::Event&);
    void compact_exit();
    void reveal_workspace(ui::Frame&);
    void liquid_workspace(ui::Rect);
    ui::Rect compact_home(ui::Id) const;
    void compact_pressure(ui::Id held = 0, ui::Rect box = {});
    ui::Rect pager_home(ui::Id) const;
    void status_toast(ui::Rect, bool sheet);
    void draw_orb(ui::Painter&, ui::Rect, ui::Id);
    void orb_input(ui::Id, ui::Id, const ui::Event&);
    void orb_action(ui::Id, int direction = 1);
    void show_ring(ui::Id, ui::Point, RingKind);
    void animate_picker(Clock::time_point);
    void dismiss_picker(std::function<void()> next = {});
    void bubble_input(const ui::Event&, bool captured);
    void bubble_paint(ui::Painter&);
    void expand_group(std::size_t index);
    void set_picker_focus(float index, bool apply);
    void ring_overlay();
    void top_menu();
    void toggle_top_menu();
    void liquid_settings(ui::Rect);
    void update_liquid(Clock::time_point now = Clock::now());
    void position_drops(Clock::time_point now, std::span<const ui::Id> layout_order = {},
                        std::span<const ui::Id> landed = {});
    void ring_input(const ui::Event&, bool captured = false);
    void ring_paint(ui::Painter&, ui::Rect);
    void place_orb(Panel, ui::Point, ui::Id source = 0);
    void pencil_tap();
    void touch_policy(TouchPolicy);
    void finger_tap(unsigned);
    bool touch_gesture(const ui::TouchGesture&);
    void update_hands(Clock::time_point);
    void toggle_favorite();
    mutable std::map<std::string, OrbGroup, std::less<>> user_groups;
    const OrbGroup& palette_group(std::string_view tag, Tool fallback) const;
    std::vector<const OrbGroup*> palette_groups() const;
    const OrbGroup& tool_family(Tool, std::string_view id = {}) const;
    std::optional<OrbTool> palette_choice(std::string_view key) const;
    void select_palette(std::string_view key);
    void move_toolbox(const ShelfBox&, std::string destination);
    std::map<ui::Id, std::string> class_targets;
    std::optional<std::pair<ShelfBox, ui::Point>> moving_box;
    void toolbox_handle(ui::Widget&, ShelfBox);
    void tool_symbol_menu(ui::Id, ui::Point, std::string key, Tool fallback);
    void remember_shortcut_view();
    const OrbGroup& shelf_family(const PanelView&) const;
    void subtool_panel(ui::Rect);
    void select_shelf(Tool);
    void open_shelf(bool details = false);
    void open_slot_editor(const OrbTool&);
    void shelf_drop(const OrbTool&, const OrbGroup&, std::size_t gap, bool copy, std::optional<ShelfBox> box = {});
    void remove_shelf_item(const OrbTool&);
    void rename_shelf_item(const OrbTool&, std::string);
    struct ShelfCreation;
    std::shared_ptr<ShelfCreation> shelf_creation;
    void create_shelf_item(ui::Id view, const OrbTool&, ShelfBox box, bool factory);
    void shelf_creation_modal(ui::Rect);
    void confirm_shelf_creation();
    std::pair<ui::Id, ui::Point> drop_position(const ui::Event&);
    void poll_shelf_samples();
    struct ShelfDrop {
        ui::Id target{};
        const OrbGroup* group{};
        std::size_t gap{};
        bool below{};
        std::optional<ShelfBox> box;
        bool operator==(const ShelfDrop&) const = default;
    };
    std::map<ui::Id, ShelfDrop> shelf_targets;
    ShelfDrop shelf_hover;
    struct Sample {
        std::weak_ptr<const brush::Style> style;
        ui::Picture picture;
        std::uint64_t used{};
        bool failed{};
    };
    struct SampleRequest {
        std::string id;
        std::shared_ptr<const brush::Style> style;
    };
    std::map<std::string, Sample> shelf_samples;
    std::future<ui::Picture> sampling;
    SampleRequest sampling_item;
    std::deque<SampleRequest> sample_queue;
    std::uint64_t shelf_tick{};
    ui::Picture shelf_picture(const Subtool&);
    // Property rows are assembled once per panel layout before pinning.
    struct PropertyList;
    PropertyList* building_properties{};
    bool collect_property(ui::Widget&);
    void display_property_rows(PropertyList&, float, float&, ui::Id);
    void property_group(std::string_view);
    void property_key(std::string_view, bool quick = true, std::string_view help = {});
    bool detailed_properties() const;
    void property_defaults(ui::Id, ui::Rect);
    void tool_parameters(float width, float& y);
    void reset_subtool(bool register_current);
    void export_subtool(const OrbTool&);
    void open_local_tools(std::string shelf);
    void choose_catalog(bool materials);
    void use_catalog(fs::path tools, fs::path materials);
    void list_local_tools();
    void local_tools(ui::Rect);
    void import_local_tool(std::string id);
    brush::sut::RegisteredTool exchange_subtool(const OrbTool&);
    const OrbGroup& orb_family(ui::Id) const;
    std::vector<OrbTool> orb_choices(const OrbGroup&, bool all = false) const;
    std::vector<OrbTool> orb_children(ui::Id) const;
    OrbTool orb_member(const OrbGroup&) const;
    void choose_orb_member(ui::Id, const OrbTool&);
    void pin_orb(const OrbGroup&, ui::Point);
    void order_orbs(float width, float height);
    OrbPlacement displayed_orb(ui::Id) const;
    ui::Id add_quick_orb(OrbRole, ui::Point, ui::Id parent = 0);
    ui::Id pager_snap(ui::Id, ui::Point, ui::Rect);
    void show_pager_snap(ui::Id);
    ui::Id finish_timing_drag(ui::Id, ui::Point, bool vertical, std::optional<ui::Id> target = {});
    void switch_row(ui::Id key, ui::Id parent, ui::Rect, std::vector<SwitchChoice>, std::size_t selected,
                    ui::Id view = 0, std::optional<SwitchTint> tint = {});
    void glass_toggle(ui::Id, ui::Id, ui::Rect, std::string, bool, std::function<void()>, bool enabled = true,
                      std::string tip = {}, ui::Id owner = 0, std::optional<Glyph> icon = {},
                      std::optional<std::array<Glyph, 2>> thumb_icons = {});
    void advance_switches(Clock::time_point);
    void advance_satellites(Clock::time_point);
    void switch_pager(ui::Id);

    ui::Rect pager_bounds(ui::Id) const;
    void pager_control(ui::Id, int& z);
    std::shared_ptr<const std::vector<PagerLane>> pager_lanes(bool light);
    void pager_input(ui::Id, const ui::Event&);
    void pager_tick(Clock::time_point);
    void pager_activate(const PagerPage&);
    std::vector<FilmOption> stage_choices(std::size_t track, std::size_t frame) const;
    void switch_display(std::size_t track, std::size_t frame, const FilmOption&);
    void display_menu(ui::Id owner, ui::Point point, std::size_t track, std::size_t frame);
    void toggle_single_stage();
    void show_versions(DrawingId owner = 0);
    void assign_version_from(DrawingId image, fs::path file = {});
    void assign_track_role(FilmTrack);
    void track_role_dialog(ui::Rect);
    void apply_track_role(bool clear);
    void assign_version_at(Placement, FilmStage);
    void version_assignment_dialog(ui::Rect);
    void apply_version_assignment();
    void import_version(ui::Id, DrawingId, FilmStage, fs::path, std::shared_ptr<void> lease = {});
    void versions_panel(ui::Rect);
    void version_sources(ui::Id, ui::Rect);
    void load_version_links(std::optional<std::vector<media::StageLink>> links = {});
    void link_artwork(ui::Id, fs::path, std::shared_ptr<void> lease = {});
    void pick_versions(ui::Id, bool folder, bool bind);
    void poll_versions(ProjectSession&);
    void bind_pixels(ui::Id, DrawingId, FilmStage, std::string, ui::Picture);
    void select_version(ui::Id, const std::string&);
    void peek_version(ui::Id, DrawingId owner, DrawingId image, FilmStage, const std::string&);
    DrawingId version_owner() const;
    bool has_edit_area() const;
    RegionSelection transform_area() const;
    void toggle_art(std::size_t, std::optional<std::size_t> plane);
    void toggle_group(std::uint64_t);
    void reset_art_checks();
    void open_pager_settings();
    void pager_settings(ui::Rect);
    std::optional<DrawingId> background_plate() const;
    void toggle_background();
    void toggle_auto_pick();
    bool sweep_color(const ui::Event&);
    void light_satellites(ui::Id, int& z);
    void light_quick_action(ui::Id, std::size_t);
    void panel_sizer(ui::Id view, ui::Id root, ui::Rect box, ui::Rect limit, bool left, bool above);
    void modifier_satellites(ui::Id, int& z);
    void modifier_overlay(int& z);
    void advance_modifier_pad(Clock::time_point);
    bool modifier_contact(const ui::Event&);
    void refresh_modifier_pad(bool release_all = false);
    unsigned surface_modifiers(unsigned raw) const;
    bool space_modifier() const { return space_held || (liquid.modifiers.held & ModifierPad::space); }
    void orbit_satellites(ui::Id, int& z);
    Tool last_brush() const;
    void toggle_tool(int direction = 1);
    void place_compact_view(ui::Id, ui::Rect, int);
    DockUI panels;
    DisplayColors display;
    struct ScreenOutput {
        DisplayColors colors;
        ICC monitor;
        std::map<std::uint64_t, DisplayColors> passive;
    };
    // Transform caches live with their surface, never with a stored drawing.
    std::map<ui::Id, ScreenOutput> surface_colors;
    ICC screen_profile;
    ColorProfile previous_profile;
    bool modal_color{};
    std::string profile_notice;
    ui::Picture proof_before, proof_after;
    void apply_color_profile(ColorProfile);
    void display_changed();
    void prepare_frame(ui::Frame&, ui::Id surface = 0, bool monitor_changed = false);
    bool canvas_surface(ui::Id id) const;
    void open_color_panel();
    void choose_icc(bool proof);
    void color_panel(ui::Rect);
    InputProfile keys;
    std::optional<InputEditor> key_editor;
    struct TemporaryInput {
        InputProfile before;
        std::set<std::string> slots, brushes;
        bool groups{};
    };
    std::optional<TemporaryInput> temporary_input;
    InputProfile persistent_input(const InputProfile&) const;
    std::string contact_subtool;
    unsigned selection_contact_action{};
    unsigned mouse_modifiers{};
    std::optional<Clock::time_point> input_save_due;
    std::future<void> input_save;
    void queue_input_settings(bool record_edit = true);
    void poll_input_settings(bool flush = false);
    void write_input_settings(const InputProfile&, const StrokeOptions&, bool save_bindings = false);
    void publish_input(const InputProfile&, const StrokeOptions&);
    fs::path binding_path() const;
    struct RotateShortcut {
        ui::Key key;
        unsigned modifiers;
        Tool family;
        std::string slot;
        Clock::time_point time;
    };
    std::optional<RotateShortcut> rotate_shortcut;
    void open_shortcuts(bool modifiers = false);
    void choose_tool(Tool, std::string_view subtool);
    void key_manager(ui::Id, ui::Rect);
    void modifier_manager(ui::Id, ui::Rect);
    void binding_options(ui::Id, ui::Rect);
    bool dispatch_shortcut(std::string_view);
    void edit_action(ui::Id, ui::Rect);
    void execute_action(std::string_view);
    void option_command(std::string_view);
    void popup_panel(ui::Rect);
    void close_popup_panel();
    void show_popup_panel(Panel, std::optional<ui::Point> center = {});
    void panel_contents(Panel, ui::Rect);
    ui::Rect popup_rect{};
    ui::Id popup_view{};
    ui::Point popup_location{};
    float ink_opacity{1};
    std::optional<ui::Point> last_pointer;
    std::optional<ui::Point> view_pointer;
    ui::Id pointer_surface{};
    bool subview_shortcut(std::string_view);
    bool key_capture(const ui::Event&);
    void commit_bindings(bool persist = true);
    void exit_bindings(std::function<void()> after = {});
    void save_all();
    bool in_light_page() const { return bool(paging_source || preview_source); }
    const Drawing& paper_owner() const;
    void register_selection();
    std::optional<ui::Key> preview_key;
    unsigned preview_modifiers{};
    const ModifierRule* modifier_rule(unsigned mask) const;
    unsigned contact_modifiers(unsigned modifiers) const;
    bool input_error{};
    std::vector<unsigned> recent_colors;
    float hue{}, wheel_hue{-1};
    ui::Picture wheel_image;
    bool turning_wheel{};
    std::optional<std::pair<ColorModel, Channels>> color_intent;
    std::map<std::pair<ColorModel, unsigned>, ui::Picture> gradients;
    std::array<unsigned, 2> ink_colors{drawing_colors.front(), 0xffffffu};
    unsigned ink_index{};
    bool transparent_ink{};
    Channels color_values(ColorModel) const;
    ui::Picture channel_gradient(ColorModel, unsigned);
    void set_channel(ColorModel, unsigned, double, bool);
    void sync_colors();
    void select_ink(unsigned);
    void pick_channel_model(ui::Id, ColorModel);
    bool shortcuts_open{}, show_modifiers{};

    bool space_held{};
    struct PlaybackPress {
        Clock::time_point down;
        std::uint64_t stamp{};
        std::string command;
    };
    std::optional<PlaybackPress> space_playback;
    ui::Affine paper_transform;
    struct ProjectedCanvas {
        ExposurePaper space;
        PaperPlacement view;
        StageSample active;
    };
    std::optional<ProjectedCanvas> projected_canvas;
    bool project_to_canvas() const;
    void update_canvas_exposure();
    void projected_references(std::vector<ReferenceView>&) const;
    struct ProjectedSource {
        DrawingKey key;
        PreviewReferenceMode mode{};
        unsigned tint{};
        bool working_half{};
        ui::Picture texture;
    };
    std::map<DrawingId, ProjectedSource> projected_sources;
    void paint_projected_canvas(ui::Painter&, std::span<const ReferenceView>);
    void paint_camera_gate(ui::Painter&, const ExposurePaper&, PaperPlacement) const;
    std::optional<std::string> edit_draft;
    std::optional<DrawingId> paging_source, preview_source;
    std::optional<std::size_t> held_digit;
    bool pending_return{};
    bool motion{}, motion_timeline{true};
    bool suppress_mapping{}, timing_edit{}, timing_options{}, solo_track{};
    struct TimingView {
        ui::Id view{};
        std::uint64_t project{};
        bool all_ticks{}, slider_left{}, visible{}, tint{};
        unsigned earlier{}, later{};
        std::size_t span{};
        ScoreBank bank{};
        bool both{};
        bool operator==(const TimingView&) const = default;
    };
    struct TimingEdit {
        TimingView view;
        Preferences before;
        LightDisplay light, retained;
    };
    std::optional<TimingEdit> timing_edit_start;
    std::optional<TimingView> temporary_timing;
    TimingView timing_values(ui::Id view) const;
    void restore_timing(const TimingView&);
    void exit_timing(std::function<void()> after = {});
    PlaybackSettings playback_settings() const;
    void exit_playback();
    std::string motion_notice;
    ui::Id active_timeline{}, playback_origin{};
    bool timeline_focus{};
    std::map<ui::Id, std::size_t> preset_pages;
    std::optional<PlaybackPreset> playing_preset;
    std::size_t playback_slot{};
    bool motion_looping() const { return playing_preset ? playing_preset->loop : loop_motion; }
    std::optional<std::pair<std::size_t, std::size_t>> visible_playback;
    std::size_t playback_first() const { return visible_playback ? visible_playback->first : range_begin; }
    std::size_t playback_last() const { return visible_playback ? visible_playback->second : range_end; }
    void pick_range(bool start, std::size_t f);
    void timeline_menu(ui::Id, ui::Id, const ui::Event&, std::size_t, std::size_t);
    void timeline_action(std::string_view, std::size_t row, std::size_t f);
    void timeline_controls(ui::Id, ui::Id, ui::Rect);
    void follow_playhead(PanelView&, std::size_t, std::size_t, std::size_t, std::size_t);
    void change_paper_color(unsigned);
    void change_paper(std::optional<ClipPaper>, bool record = true);
    std::optional<ClipPaper> preview_paper;
    void paper_controls(ui::Rect, bool full);
    void timeline_span(ui::Id, std::size_t);
    void timeline_zoom_changed(ui::Id, std::size_t);
    mutable StageListing stage_cache, workspace_cache;
    const StageListing& stage_listing(bool edit) const;
    const StageListing& stage_listing() const { return stage_listing(timing_edit); }
    const StageListing& workspace_listing() const { return stage_listing(false); }
    void apply_workspace_stage();
    void reveal_pager_track(MotionTrack, const PagerFolders&, std::optional<Placement> origin);
    void apply_workspace_button(ui::Id, ui::Rect);
    const StageDisplay& stage_options() const;
    bool stage_filtered() const;
    bool stage_shown(MotionTrack) const;
    bool stage_video(std::uint64_t) const;
    void reset_stage_display();
    void invalidate_stage();
    void set_timeline_edit(bool);
    const TimelineStage& display_stage() const;
    bool group_paper(const StageNode&) const;
    mutable std::map<DrawingId, std::pair<DrawingKey, bool>> group_paper_cache;
    void apply_composition(TimelineStage);
    void commit_composition(TimelineStage);
    StageTransfer stage_transfer(StageId, bool multi = true) const;
    std::string_view stage_target_problem(const StageTransfer&, StageId parent) const;
    ui::MenuItem stage_destinations(const StageTransfer&) const;
    void stage_destination(const StageTransfer&, std::string_view);
    void move_stage_rows(const StageTransfer&, StageId parent, StageId neighbor = 0, bool after = false);
    std::optional<StageSelector> stage_selector;
    void select_stage(ui::Id, ui::Point anchor, ui::Id browser = 0);
    void stage_select_panel();
    void set_stage_filter(std::optional<std::set<StageId>>);
    std::optional<StageEditor> stage_editor;
    void edit_stage(StageId);
    void stage_panel();
    void stage_editor_close(bool commit);
    void nudge_stage(int x, int y);
    void stage_group(std::span<const StageId>, bool camera);
    bool directory_groups_available() const;
    void rebuild_directory_groups();
    void ungroup_stage(StageId);
    void change_stage_groups(TimelineStage);
    void stage_menu(ui::Id, ui::Point, StageId);
    void stage_control(ui::Id, ui::Rect);
    bool focus_stage(std::size_t, ui::Id, const ui::Event&);
    void stage_line(ui::Painter&, const StageLine&, ui::Rect, bool, bool);
    void stage_marker(ui::Painter&, const StageLine&, ui::Rect, bool, std::size_t, std::size_t, double, double);
    void browser_timing(ui::Id, ui::Rect&, const media::LayerCatalog&);
    void choose_clip_sheet(ui::Id, std::size_t);
    struct TimelineTouch {
        ui::Id view;
        double start, span;
    };
    std::optional<TimelineTouch> timeline_touch;
    bool touch_timeline(const ui::TouchGesture&);
    std::pair<std::size_t, std::size_t> timeline_point{};
    ui::Id timing_view{};
    std::set<int>& onion_steps{project.light_display().steps};
    bool& light_hidden{project.light_display().hidden};
    bool& onion{project.light_display().onion};
    int onion_side{};
    bool& color_onion{project.light_display().color_onion};
    unsigned& earlier_ink{project.light_display().earlier};
    unsigned& later_ink{project.light_display().later};
    struct GridDrag {
        enum Type { Ruler, Slider, Pan, Cell, Hand } type{};
        ui::Point start{};
        std::size_t page{}, row{}, track{}, frame{};
        bool moved{}, multiple{}, extend{}, clone{}, twice{};
        std::optional<TimelineEdge> edge;
        std::size_t edge_frame{};
        ScoreBank bank{};
        std::uint64_t sheet_revision{}, mapping_revision{}, timing_revision{};
        std::optional<TimelineMove> preview;
        TimelineCell target{};
        std::string problem;
        ui::Id view{}, control{};
        ui::Point offset{};
        double speed{}, remainder{};
        ui::Point pointer{}, edge_velocity{};
        bool copy_on_drop{};
        Clock::time_point last_tick{};
    };
    std::optional<TimelineMove> replace_exposures;
    void timing_replace_dialog(ui::Rect);
    void timing_apply(TimelineMove, bool replace = false);
    void timing_menu(ui::Id, ui::Point, std::size_t row, std::size_t frame);
    bool can_cancel_exposure(ScoreBank, std::size_t row, std::size_t at) const;
    ui::MenuItem cancel_exposure_item(ScoreBank, std::size_t row, std::size_t at, bool timeline) const;
    void cancel_exposure(ScoreBank, std::size_t row, std::size_t at);
    void quick_draft(std::size_t at);
    void insert_draft_layer();
    void seek_timeline(std::size_t row, std::size_t f);
    void linked_timeline(ui::Rect);
    std::optional<GridDrag> grid_drag;
    struct RowDrag {
        ui::Id control{}, view{};
        std::uint64_t project{}, epoch{};
        std::size_t timeline{}, origin{};
        StageId source{};
        ui::Point press{}, pointer{};
        bool moved{};
        Clock::time_point scroll{};
        StageTransfer transfer;
        StageDrop drop;
        std::uint64_t timing{}, media{};
    };
    std::optional<RowDrag> row_drag;
    TrackKey display_key(const StageNode&) const;
    bool preview_ordered() const;
    bool mixed_timeline() const;
    void reset_display_order();
    bool track_eye(const StageLine&) const;
    bool node_eye(const StageNode&, std::size_t at) const;
    void timeline_eye(StageId, unsigned modifiers, std::optional<std::size_t> reveal = {});
    bool show_exposure(MotionTrack, std::size_t at);
    struct ExposureTap {
        std::uint64_t serial{};
        ui::Id view{};
        std::size_t timeline{};
        MotionTrack lane;
        std::size_t cell{};
        ui::Point point{};
        Clock::time_point time{};
    };
    std::optional<ExposureTap> last_exposure_tap;
    bool double_exposure_tap(const ui::Event&, ui::Id view, MotionTrack, std::size_t cell, bool twice);
    bool artwork_visible() const;
    void layer_eye(std::optional<std::size_t>, std::optional<std::size_t>, std::uint64_t group, unsigned);
    void eye_button(ui::Id, ui::Id, ui::Rect, bool on, std::string, std::function<void(unsigned)>, bool enabled = true);
    void store_track(const TrackKey&, const TrackAppearance&, bool save);
    void scroll_display_row(Clock::time_point);
    void scroll_playhead(Clock::time_point);
    std::optional<std::size_t> displaying_exposure, displayed_exposure;
    struct PlaybackProbe {
        Clock::time_point begin{}, first{}, last{};
        std::vector<double> intervals;
        std::size_t skipped{};
        bool active{};
        void presented(std::size_t, std::optional<std::size_t>, std::size_t count);
    } playback_probe;
    void check_playback();
    std::optional<ui::Point> motion_tap;
    Clock::time_point motion_tapped{};
    ui::Device motion_tap_device{};
    void leave_motion();
    std::size_t motion_frame{};
    Clock::time_point playback_due{Clock::time_point::max()};
    MotionSelection motion_draft;
    bool draft_loop{}, draft_visible{}, draft_shadow{}, draft_playhead{};
    ui::Id playback_timeline() const;
    std::optional<std::pair<std::size_t, std::size_t>> viewport_range(ui::Id) const;
    void play_visible_range(ui::Id, bool);
    std::pair<std::size_t, std::size_t> motion_draft_range();
    void manual_range();
    std::map<MotionTrack, ui::Id> track_buttons;
    void select_motion_tracks(MotionSelection::Mode, std::optional<MotionTrack> toggle = {});
    std::vector<MotionTrack> playback_tracks(const MotionSelection&) const;
    bool motion_options{}, motion_autoplay{};
    void request_playback_frame();
    bool poll_playback_frame();
    ui::Picture playing_picture, playing_paper;
    std::optional<PreviewPixel> playing_paper_color;
    std::optional<FrameToken> playing_key;
    std::optional<std::size_t> visible_motion_frame;
    ExposureScope exposure_scope(bool playback);
    void collect_playback_layers(PlaybackLayers&, const MotionSelection&, const PlaybackPreset*) const;
    bool exposure_current() const;
    ThumbnailRequest playback_output{};
    void queue_mixtures(MotionPlan, std::optional<ReadyMotion>, std::vector<std::size_t>, ThumbnailRequest);
    void refill_mixture(std::size_t index);
    void prefetch_motion(bool playback);
    void finish_exposures();
    void clear_exposures();
    void set_exposure_mode(unsigned);
    const Assignment* completion_at(std::size_t, std::size_t) const;
    const Assignment* film_completion(DrawingId) const;
    void mark_films(std::span<const DrawingId>);
    void mark_complete(bool canvas_only = false);
    void canvas_completion(ui::Id parent, ui::Rect bounds);
    void paint_completion(ui::Painter&, ui::Rect, std::size_t, std::size_t, bool);
    void track_display(ui::Id, ui::Rect);
    bool timeline_background() const;
    void toggle_timeline_background();
    bool separate_background() const;
    void timeline_background_button(ui::Id, ui::Rect);
    TrackAppearance video_appearance(const MediaClip&) const;
    std::span<const MediaClip> preview_media() const;
    struct TrackPopover {
        ui::Id view{};
        bool from_settings{};
        ScoreBank bank{};
        std::uint64_t serial{};
        ui::Rect origin;
        std::optional<std::size_t> swatches;
        float scroll{};
        bool reveal{};
    };
    std::optional<TrackPopover> track_popover;
    const TrackMix& track_appearances() const;
    void show_banks(ScoreBank, bool both);
    void focus_bank(ScoreBank, std::size_t row);
    void bank_menu(ui::Id, ui::Point);
    std::size_t visual_tracks() const;
    std::size_t visual_row(ScoreBank, std::size_t) const;
    MotionTrack logical_row(std::size_t) const;
    std::vector<std::pair<MotionTrack, ExposureStyle>> combined_tracks(const MotionSelection* = nullptr,
                                                                       const PlaybackPreset* = nullptr) const;
    bool combined_canvas() const;
    std::vector<std::pair<DrawingId, ExposureStyle>> combined_exposures() const;
    void track_preview_panel();
    void update_track(const TrackKey&, const TrackAppearance&, bool save);
    void invalidate_tracks(bool save);
    void track_preview_button(ui::Id parent, ui::Rect);
    void work_panel(ui::Rect);
    void work_report(ui::Rect, ui::Id, const WorkReport&);
    void navigate_work(const DrawingTask&, ui::Id, std::size_t, bool);
    void people_panel(ui::Rect);
    void write_work(ui::Id, WorkEdits, fs::path copy = {});
    void finish_work();
    void task_panel(ui::Rect);
    ProcessMemory usage;
    Clock::time_point memory_tick{};
    std::string memory_text() const;
    void sample_memory();
    void update_tasks();
    struct FilmDrop {
        enum Target { None, CanvasView, TimelineCell, LocalLight, SharedLight } target{};
        DrawingId drawing{};
        ui::Id surface{}, view{};
        ui::Rect area;
        std::size_t track{}, frame{};
        ScoreBank bank{ScoreBank::Derived};
    };
    std::optional<FilmDrop> film_drop;
    struct LightSlot {
        DrawingId owner{};
        ReferenceScope scope{ReferenceScope::Drawing};
        std::size_t gap{};
        ui::Id surface{};
        ui::Rect area{};
        ui::Point cursor{};
        bool on_canvas{}, above{}, fan{};
        std::size_t visual_gap{};
    };
    struct PaperDeck {
        std::uint64_t serial{};
        LightSlot slot;
        std::optional<ReferenceScope> origin;
        DrawingId moving{};
        std::string title;
        ui::Picture image;
        Clock::time_point started{}, ended{}, last{};
        std::vector<DrawingId> pages;
        ui::Rect original;
        ui::Affine transform;
        float release_progress{};
        bool settled{};
    };
    struct DeckPage {
        DrawingKey key;
        ui::Picture front, back;
    };
    struct ImagePin {
        Version version;
        DocumentData data;
    };
    struct PendingPin {
        std::uint64_t serial{};
        LightSlot slot;
        std::string title;
        std::function<ImagePin()> read;
        bool layer{};
    };
    std::optional<PaperDeck> paper_deck;
    std::map<DrawingId, DeckPage> page_faces;
    std::future<DeckPage> loading_face;
    std::map<ui::Id, ui::Id> deck_surfaces;
    std::map<ui::Id, std::function<std::size_t(ui::Point)>> table_gaps;
    std::deque<PendingPin> image_pins;
    std::future<ImagePin> pinning;
    bool drag_reference(const ui::Event&, bool release, ReferenceKey, const BrowserItem* external = nullptr,
                        ui::Picture shown = {}, std::optional<ReferenceScope> origin = {},
                        std::shared_ptr<void> lease = {});
    std::optional<LightSlot> light_slot(ui::Point, ui::Id);
    bool accept_light_drop(const ui::DroppedFile&);
    void drop_picture(LightSlot, const BrowserItem&, ui::Picture, std::shared_ptr<void>);
    void insert_film(const LightSlot&, ReferenceKey, std::optional<ReferenceScope>);
    void deck_overlay(ui::Id);
    void paint_deck(ui::Painter&, ui::Rect);
    void close_deck(bool settle = false);
    void update_deck();
    std::map<ui::Id, ui::Id> film_hints;
    std::map<ui::Id, std::pair<ui::Id, ReferenceScope>> light_drop_targets;
    void film_ghosts();
    void clear_film_drop();
    void move_film(DrawingId, const ui::Event&, bool release);
    bool timeline_drop(FilmDrop&, ui::Id, ui::Id, ui::Point);
    void drop_on_sheet(DrawingId, std::size_t, std::size_t);
    void add_reference(DrawingId, ReferenceScope);
    std::optional<Reference> selected_reference() const;
    void choose_reference(const Reference&);
    void change_reference(DrawingId);
    void reset_light(const Reference&);
    std::optional<LightEditor> light_editor;
    void open_light_settings();
    void light_preferences(ui::Rect);
    void show_original(bool follow);
    void register_neighbors();
    void adjust_reference_opacity(ReferenceScope);
    void step_light(int direction);
    void light_opacity(unsigned);
    // An eye change can reuse the last two composite images. Zero is the master eye.
    void refresh_light(std::optional<DrawingId> visibility = {});
    void remove_light(bool all);
    void clear_light_tables(bool restore);
    void open_light_tint(const Reference&);
    void light_tint_dialog(ui::Rect);
    void preview_light_tint();
    void reference_color(Reference&) const;
    float light_toolbar(ui::Rect);
    void light_table_panel(ui::Rect);
    void use_motion_cache();
    MotionFrames clip;
    std::vector<FrameToken> motion_keys;
    std::vector<ReferenceKey> light_refs;
    std::uint32_t light_registration() const;
    std::size_t light_index{}, motion_scroll{};
    std::string motion_from, motion_to;
    unsigned active_modifiers{};
    enum class Navigation { None, Pan, Zoom, Rotate, Resize, Pick, Scrub };
    std::size_t scrub_origin{};
    std::vector<std::size_t> scrub_exposures;
    ProcessSettings view_config;
    // Visual-only slider edits. Saving and undo always see the settled document.
    struct SliderPreview {
        ui::Id control{};
        std::uint64_t serial{};
        DrawingKey owner;
        std::stop_source stop;
        std::function<void(DocumentData&)> pending;
        std::optional<GridState> grid;
        std::optional<RenderedArea> patch;
    };
    std::shared_ptr<SliderPreview> slider_preview;
    std::future<std::pair<std::shared_ptr<SliderPreview>, PreviewImage>> slider_job;
    void preview_slider(ui::Id, std::function<void(DocumentData&)> edit = {});
    void discard_slider();
    void poll_slider();
    void bind_opacity(ui::Widget&, std::uint64_t folder, std::function<void(unsigned)> apply, bool percent = false);
    struct TonePreview;
    std::shared_ptr<TonePreview> tone_preview;
    std::future<void> tone_job;
    std::optional<RenderedArea> tone_patch;
    void preview_tone(ui::Point origin, ui::Point at);
    void discard_tone();
    void poll_tone();
    void move_pattern(Document&, ui::Point origin, ui::Point at);
    void pattern_options(Output, float, float&);
    void draw_grid(ui::Painter&, Document&, double);
    void arc_options(Tool, const ToolRecipe&, float, float&);
    enum class ArcHandle { Radius, Centre, Start, End, Rotate };
    struct ArcEdit {
        ArcHandle handle;
        TextArc before, now;
        std::array<int, 2> origin, centre;
        std::uint64_t identity{};
        double angle{};
        float scale{};
        double accumulated{};
    };
    std::optional<ArcEdit> arc_edit;
    bool edit_arc(const ui::Event&, ui::Point);
    void place_arc(ui::Point, ui::Point);
    void draw_text_circle(ui::Painter&, double);
    struct PickState;
    std::shared_ptr<PickState> pick_state;
    std::optional<ui::Point> pick_start;
    std::optional<unsigned> pick_preview;
    std::future<void> pick_job;
    void pick_move(ui::Point doc, bool initial, bool release);
    void pick_area(ToolPoint, ToolPoint, Form);
    void poll_pick();
    void discard_pick();
    void draw_picker(ui::Painter&);
    void scrub_move(ui::Point, bool release);
    void view_options(Tool, const ToolRecipe&, float, float&);
    void pick_filters(Tool, const ProcessSettings&, float, float&);
    bool drag_selection{};
    void move_art(ui::Point, ui::Point, bool from_selection);
    unsigned move_pitch(ui::Point start, bool from_selection) const;
    unsigned helper_move_pitch{1};
    ReferenceControls reference_input() const;

    Navigation navigation{};
    ui::Point drag_start{}, start_pan{}, start_paper_center{};
    unsigned navigation_trigger{};
    ui::Device navigation_device{};
    std::uint64_t navigation_pointer{};
    ui::Id navigation_surface{};
    bool zoom_travelled{};
    double start_zoom{}, start_angle{};
    double start_width{}, preview_width{};
    ui::Point brush_resize_origin(double scale);
    double brush_width(Tool, double scale);
    std::string width_caption(Tool, double pixels, double scale);
    bool has_pen_arcs();
    bool brush_size_locked(Tool) const;
    ui::Widget size_lock_button(ui::Id, ui::Id, ui::Rect, std::string_view slot, int z = 0);
    void size_slider(ui::Id, ui::Rect, double lo, double hi, double value, std::function<void(double)>);
    ui::Rect arc_lock_bounds(ui::Id) const;
    void set_brush_width(Tool, double pixels, double scale);
    void pen_arcs(ui::Id, int& z);
    ui::Rect arc_bounds(ui::Id) const;
    ui::Point arc_point(ui::Id, unsigned, double) const;

    Tool effective_tool{Tool::Pen};
    std::vector<ui::Point> helper;
    std::vector<PenAxes> helper_axes;
    ui::Device helper_device{};
    std::vector<double> helper_pressure;
    std::optional<DrawingKey> helper_owner;
    struct PointPath;
    std::shared_ptr<PointPath> point_path;
    bool point_current() const;
    bool point_input(const ui::Event&, ui::Point, bool tablet);
    void back_point();
    void finish_points(bool close);
    void path_controls(ui::Rect);
    void paint_points(ui::Painter&);
    void hover_points(ui::Point);
    void queue_figure(Tool, std::span<const ui::Point>);
    // An asynchronous presenter can return an older frame while the next
    // pen update is already waiting. Pair acknowledgments with their input.
    struct PenPresentation {
        Clock::time_point contact, packet;
        bool ended{};
    };
    std::optional<PenPresentation> submitted_ink;
    std::optional<PenRate> trace_completed;
    // One record per on-screen tab. Only counters and times stay in memory.
    std::array<PenRate, 4> pen_reports{};
    std::size_t pen_report{};
    bool reporting_pen{}, show_pen_reports{};
    std::string pen_summary_csv() const;
    void pen_reports_page(ui::Rect);
    void frame_presented();
    void finish_pen_trace(const StrokeQueue::Update&);
    Clock::time_point presenting{};
    PenRate pen_rate;
    ui::Event pointer_event;
    std::size_t cursor_group{};
    bool cursor_dirty{};
    bool native_cursor{};
    struct ResizePointers;
    std::shared_ptr<ResizePointers> resize_pointers;
    struct ResizeHover {
        ui::Id control{}, view{}, surface{};
        ui::Point at{};
        ui::Device device{};
        unsigned modifiers{};
    };
    std::optional<ResizeHover> resize_hover;
    struct ResizeArrow {
        ui::Axis axis;
        bool diagonal;
        ResizeArrow(ui::Axis axis, bool diagonal = false) : axis(axis), diagonal(diagonal) {}
        bool operator==(const ResizeArrow&) const = default;
    };
    std::optional<ResizeArrow> resize_cursor;
    void resize_input(ui::Id control, ui::Id view, const ui::Event&);
    std::optional<ResizeArrow> resize_direction();
    std::optional<ui::Axis> timeline_resize_direction(const ResizeHover&);
    void set_resize_cursor(std::optional<ResizeArrow>);
    ui::Rect cursor_area{};
    struct SizePreview {
        Clock::time_point until{};
        std::optional<ui::Point> last_canvas_point;
        std::weak_ptr<const brush::Mask> source;
        ui::Picture silhouette;
        DrawingId drawing{};
        double width{};
    } size_preview;
    void preview_brush_size();
    bool paint_brush_tip(ui::Painter&, ui::Point, float, Tool, bool resizing);
    bool paint_size_preview(ui::Painter&);
    void clear_cursor();
    void sync_cursor();
    void paint_cursor(ui::Painter&);
    float cursor_size(Tool);
    Tool cursor_tool() const;
    bool cursor_blocked(Tool) const;
    void trackpad(const ui::Event&);
    std::optional<ui::Point> cursor;
    bool helper_drag{};
    ui::Picture mask_preview, selection_mask;
    std::optional<std::size_t> guide_hit;
    struct ObjectEdit;
    std::shared_ptr<ObjectEdit> object_edit;
    bool object_input(const ui::Event&, ui::Point);
    void paint_objects(ui::Painter&);
    void cancel_object_edit();
    void select_objects(std::span<const std::pair<std::size_t, std::size_t>>, const ToolParameters&);
    bool edit_lettering(const ui::Event&, ui::Point);
    void paint_lettering_controls(ui::Painter&);
    struct LetteringEdit;
    std::shared_ptr<LetteringEdit> lettering_edit;
    void edit_guide(ui::Point at);
    std::optional<TransformSession> free_transform;
    std::optional<CanvasBoundary> canvas_size;
    void begin_canvas_size(bool all);
    void poll_canvas_size();
    void cancel_canvas_size();
    void apply_canvas_size();
    void paint_canvas_size(ui::Painter&);
    void canvas_size_pointer(const ui::Event&);
    void canvas_size_controls(ui::Rect);
    void animation_paper_dialog(ui::Rect);
    std::optional<AppliedTransform> applied_transform;
    void paint_applied_transform(ui::Painter&, ui::Sampling);
    std::vector<TransformJob> transform_jobs;
    void begin_transform(bool references, std::optional<ReferenceTarget> target = {});
    void select_art_plane(std::size_t layer, std::size_t plane);
    bool layer_move_tool() const;
    std::optional<ReferenceTarget> layer_move_target() const;
    ReferenceValues reference_values(const TransformSession&) const;
    void reference_options(float width, float& y);
    void change_reference(ReferenceChange, double value, bool finish = true);
    void sync_reference_values();
    void position_reference_center(ContinuousViewPoint, std::size_t choice = 0);
    void reset_reference_transform();
    void finish_reference_transform();
    bool touch_placement(const ui::TouchGesture&);
    std::vector<std::pair<ReferenceTarget, std::string>> placement_targets() const;
    bool can_move_reference() const;
    void move_media(std::uint64_t id);
    void prepare_placement(TransformSession&, ReferenceTarget);
    bool placement_current(const PlacementEdit&) const;
    bool prepare_placement_preview(PlacementEdit&);
    void publish_placement();
    void paint_placement(ui::Painter&, const ui::Picture&, const Homography&, float opacity, int width, int height,
                         const PaperPlacement* space = nullptr, std::uint64_t video_id = 0);
    bool transform_current() const;
    void poll_transform();
    void accept_transform();
    bool nudge_art(int x, int y);
    void calculate_transform();
    void cancel_transform();
    void set_transform_box(const TransformBox&);
    void sync_light_fields(std::span<const Reference>);
    std::optional<TransformBox::Handle> transform_target(const ui::Event&) const;
    bool transform_owns_input(const ui::Event&) const;
    void transform_input(const ui::Event&, ui::Point);
    void paint_transform(ui::Painter&);
    void transform_controls(ui::Rect);
    Homography transform_view() const;
    std::array<ui::Point, 11> transform_handles() const;
    void transform_selection(ui::Point start, ui::Point end);
    void flip_selection(bool vertical);
    void paint_guides(ui::Painter&);
    std::optional<bool> group_visible(std::string_view) const;
    bool toggle_layer_group(std::string_view);
    void paint_selection_tools(ui::Painter&);
    void selection_options(Tool, float, float&);
    void line_selection_options(float width, float& y);
    struct LineHighlight;
    std::shared_ptr<LineHighlight> line_highlight;
    std::future<std::shared_ptr<LineHighlight>> pending_line_highlight;
    void poll_line_highlight();
    void paint_line_highlight(ui::Painter&);
    struct RangeStroke;
    std::shared_ptr<RangeStroke> range_stroke;
    struct JoinFeedback;
    std::shared_ptr<JoinFeedback> join_feedback;
    void pressure_ir_panel(ui::Rect);
    void capture_join_targets(StrokeOptions&) const;
    void join_contact(const StrokeOptions&, const ui::Event&, ui::Point, double pressure);
    void monitor_pressure(const ui::Event&);
    void poll_join_feedback();
    void retract_join_vertex();
    void end_join(StrokeOptions* output = nullptr);
    bool copy_join_brush(StrokeOptions&) const;
    bool outline_region(StrokeOptions&) const;
    void paint_join_feedback(ui::Painter&);
    std::span<const std::vector<VectorPoint>> highlighted_ends() const;
    void select_region(RegionSelection, const std::string& label);
    void queue_filter(StrokeOptions, std::string);
    DrawingId selection_owner{};
    std::uint64_t selection_generation{};
    ui::Rect selection_damage{};
    Clock::time_point dash_tick{};
    unsigned dash_phase{};
    void update_ants(Clock::time_point);

    std::shared_ptr<FrameStore> frames;
    void configure_cache();
    void performance_controls(ui::Rect);
    std::array<std::string, 4> performance_fields;
    std::string performance_error;
    bool apply_performance();
    CachePolicy performance_policy;
    bool performance_film{}, performance_gpu{};
    unsigned performance_exposure{};
    std::shared_ptr<FrameStore> playback_store;
    bool performance_editing{};
    RenderService renderer;
    Plugins plugins;
#ifndef RETAS_MOBILE
    std::unique_ptr<sdk::Endpoint> sdk_endpoint;
    std::uint64_t sdk_focus{};
    struct ExtensionManager;
    std::shared_ptr<ExtensionManager> extension_manager;
    std::map<std::string, std::vector<std::string>> session_plugin_tags;
    void sdk_start_plugins();
    void sdk_manager_update();
    void sdk_manager_apply();
    void sdk_manager_close();
    void sdk_manager_restore(const std::map<std::string, bool>&);
    void sdk_manager_import(std::vector<ui::PickedPhoto>);
    void sdk_manager_drop(ui::DroppedFile);
    void sdk_manager_backup(bool configuration, bool all);
    void sdk_plugin_directory(const fs::path&);
    void sdk_manager_review(ui::Rect);
    struct PreferencePages;
    std::shared_ptr<PreferencePages> sdk_preferences;
    std::string sdk_preferred_plugin, sdk_preferred_panel;
    bool sdk_settings_tab{};
    void sdk_open_preferences(std::string plugin = {});
    void sdk_preferences_panel(ui::Rect);
    bool sdk_preferences_dirty() const;
    bool sdk_collect_preferences(PluginPreferences&);
    void sdk_close_preferences();
    void sdk_drop_preferences(std::uint64_t activation);
    bool sdk_preferences_key(const ui::Event&);
    void sdk_preferences_scrolled();
    sdk::View sdk_view();
    star::Result sdk_request(const PluginCaller&, const star::Packet&);
    void sdk_unload(std::uint64_t);
    void sdk_poll();
    int sdk_history(bool redo);
    void sdk_checkpoint();
    std::map<std::pair<std::string, std::string>, double> sdk_values;
    struct ExtensionContact {
        std::vector<Contribution> stages;
        std::vector<std::pair<VectorBrushStrokeSample, PenAxes>> pending;
        unsigned modifiers{};
        uint64_t color{};
        int width{};
        bool proposal{};
        std::string target, session, interaction;
        std::optional<ui::Rect> selection;
        std::vector<ui::Point> path;
    };
    std::vector<Contribution> sdk_stages;
    std::shared_ptr<ExtensionContact> sdk_contact;
    struct ExtensionForm {
        Contribution command, control;
        DrawingKey key;
        uint64_t serial{}, view{};
        std::map<std::string, std::string> values;
        std::map<std::string, ui::Id> fields;
        ui::Id submit{};
        std::string error;
    };
    std::shared_ptr<ExtensionForm> sdk_form;
    std::function<void()> sdk_action_after_layout;
    enum class PromptResult { Execute, Opened, Blocked };
    PromptResult sdk_prompt(const Contribution&, const Contribution&, const std::string&);
    void sdk_form_panel(ui::Rect);
    void sdk_submit();
    bool sdk_input(std::string_view phase, VectorBrushStrokeSample* first = nullptr, StrokeOptions* brush = nullptr);
    void sdk_cancel_contact();
    star::Result sdk_route_contact(const ExtensionContact&, std::string_view phase);
    bool sdk_toggle_stage(std::string_view);
    bool sdk_stage_selected(const Contribution&) const;
    std::set<std::pair<uint64_t, std::string>> sdk_failed_slots;
    std::map<uint64_t, std::vector<Binding>> sdk_default_keys;
    void sdk_failed(const Contribution&);
    struct TimingPreview {
        Contribution item;
        uint64_t serial{}, revision{};
        std::string session;
        size_t page{}, track{}, offset{}, position{};
        ScoreBank bank{};
        std::vector<std::pair<size_t, std::string>> rows;
        bool play{};
        std::chrono::steady_clock::time_point next{};
    };
    std::shared_ptr<TimingPreview> sdk_timing;
    bool sdk_show_timing(std::string_view);
    void sdk_poll_timing();
    void sdk_timing_panel(ui::Rect);
    bool sdk_timing_seek(size_t);
    struct ProviderPreview;
    std::shared_ptr<ProviderPreview> sdk_filter;
    bool sdk_media(std::string_view);
    void sdk_poll_filter();
    void sdk_filter_panel(ui::Rect);
    ui::Picture sdk_filter_picture(DrawingId) const;
    void sdk_finish_filter(bool apply);
    bool sdk_controls(std::string_view slot, ui::Id parent, float& y, float width, std::string_view owner = {});
    bool sdk_replace(std::string_view slot) const;
    bool sdk_shortcut(std::string_view);
    void sdk_commands();
    void sdk_command(const Contribution&, std::optional<double> value = {});
    void sdk_widget(const Contribution&, ui::Id, ui::Rect);
    void sdk_overlay(ui::Painter&, ui::Rect);
#endif
    ui::Window* window{};
    SessionHistory history;
    fs::path session_path() const;
    void restore_session();
    void restore_view(RestoredSession);
    SessionVersion version() const;
    bool checkpoint(bool force = false, bool quit = false, bool discard = false);
    void poll_checkpoint();
    void queue_sheet(const fs::path&, bool batch);
    void start_batch(const fs::path&);
    bool modal_references{}, modal_previews{};
    std::future<Project> opening;
    CanvasTarget opening_target{CanvasTarget::Current};
    std::uint64_t opening_owner{};
    Tool preferred_tool{Tool::Pen};
    std::string plugin_scan_error;
    ui::Id dynamic_id{};
    bool vertical{}, playing{}, rebuild{true}, modal_plugins{}, dialog{};
    bool hide_panels{}, modal_settings{};
    bool modal_mapping{}, show_all_candidates{}, settings_error{};
    std::optional<std::string> interval_edit;
    bool apply_autosave_interval();
    bool observe_autosave_edits();
    unsigned settings_page{};
    float display_scroll{};
    float registration_scroll{};
    std::size_t ratio_index{};
    std::string ratio_edit, ratio_message;
    std::optional<PluginInfo> trust_request;
    std::optional<DrawingId> candidate;
    struct FilmAssignment {
        Placement at;
        std::uint64_t serial{}, sheet{}, timing{}, mappings{};
        std::string number, error;
    };
    std::optional<FilmAssignment> film_assignment;
    bool can_assign_film(std::size_t row) const;
    void assign_film(std::size_t row, std::size_t f);
    std::vector<DrawingId> assignment_choices() const;
    void apply_assignment();
    bool modal_report{}, modal_assignment{}, modal_controls{};
    ExposureReport report;
    std::size_t report_start{}, control_start{};
    std::optional<Assignment> draft;
    std::chrono::steady_clock::time_point start_time;
    std::size_t play_start{};
    std::string status;
    StrokeOptions options;
    BrushBook brush_book;
    std::shared_ptr<BrushEditor> brush_editor;
    void brush_fields(const std::shared_ptr<BrushEditor>&, unsigned, bool, float, float&);
    std::map<std::string, brush::Preset> temporary_brushes;
    void exit_brushes();
    void start_brushes();
    void poll_brush_preview();
    void poll_brushes();
    void open_brushes();
    void close_brushes();
    void edit_brush(std::string_view);
    void brush_panel(ui::Rect);
    void brush_properties(float width, float& y);
    void update_brush(const std::function<void(brush::Style&)>&, bool relayout = true);
    const Subtool* active_tip() const;
    void register_brush(bool clone);
    void remove_brush();
    void queue_brush_import(fs::path, std::shared_ptr<void> lease = {}, std::optional<ShelfBox> = {});
    void import_brushes(std::optional<ShelfBox> = {});
    void write_brush_override(brush::Preset);
    void ink_action(std::string_view);
    SizeSteps size_steps;
    double next_width(ToolSize, bool larger);
    double next_tip_size(const brush::Style&, bool larger);
    std::vector<ui::TabletInfo> tablets;
    std::future<std::vector<ui::TabletInfo>> checking_tablets;
    Clock::time_point next_tablet_scan{};
    ui::TabletModel last_tablet{}, contact_tablet{};
    void poll_tablets();
    void tablets_changed(std::vector<ui::TabletInfo>);
    ui::TabletModel tablet_model(const ui::Event&) const;
    ui::TabletModel update_tablet(const ui::Event&);
    std::string tablet_name(ui::TabletModel) const;
    void choose_tablet(ui::TabletModel);
    std::optional<PressureEditor> calibration;
    double tablet_pressure(const ui::Event&) const;
    void open_pressure(bool tilt = false);
    void pressure_panel(ui::Rect);
    void pressure_sample(const ui::Event&, ui::Rect);
    void poll_pressure();
    void close_pressure(bool apply, bool persist = true);

    ui::Point previous{}, box_start{}, box_end{};
    ui::Rect paper{}, canvas_view{}, canvas_input{};
    bool canvas_is_root{};
    ui::Point screen_center();
    double owner_dpi() const;
    void set_view_angle(double degrees);
    struct HoverPicker;
    struct ColorSweep {
        DrawingKey key;
        std::uint64_t owner{};
        ui::Point last;
        std::optional<std::size_t> plane;
        unsigned tint{};
        std::optional<std::size_t> layer;
        std::shared_ptr<plane_pick::Query> query;
    };
    std::optional<ColorSweep> color_sweep;
    std::shared_ptr<HoverPicker> hover_picker;
    bool begin_hover(const ui::Event&);
    bool hover_input(const ui::Event&);
    void hover_tick(Clock::time_point);
    void end_hover(bool accept);
    void paint_hover(ui::Painter&);
    std::optional<ui::Point> point_release;
    std::optional<Inspection> inspection;
    StrokeQueue strokes;
    struct StationaryBrush {
        static constexpr auto interval = std::chrono::milliseconds(100);
        VectorBrushStrokeSample sample;
        PenAxes axes;
        Clock::time_point next;
    };
    std::optional<StationaryBrush> stationary;
    void paint_at_rest(Clock::time_point);
    enum class ContactSave { None, Drawing, All };
    ContactSave contact_save{};
    void save_notice(ui::Rect);
    void save_problem(ui::Rect);
    void confirm_replace();
    void save_separately();
    bool replaceable_target() const;
    bool recovery_pending() const;
    bool save_after_contact(std::string_view);
    std::unique_ptr<StrokeQueue::Contact> gesture;
    std::deque<std::function<void()>> deferred;
    struct ClipboardWork;
    std::future<std::shared_ptr<ClipboardWork>> clipboard_work;
    bool queue_clipboard(std::string_view);
    void poll_clipboard();
    bool releasing() const {
        return clipboard_work.valid() || (gesture && gesture->releasing()) ||
               (free_transform && free_transform->after_commit);
    }
    void drain_input();
    void show_stroke(StrokeQueue::Update, DrawingKey);
    ui::Picture stroke_picture(const Cached&, std::span<const PreviewPixel>, Rect, std::span<const ReferenceView>);
    void paint_ink_updates(ui::Painter&, ui::Sampling, bool saved = true);
    std::size_t computed_packets{};
    double stamp_ms{}, inbox_ms{};
    ui::Picture assembled;
    struct CompositeSource {
        DrawingKey key;
        int opacity{};
        ReferenceBlend blend{};
        ReferencePose pose{};
        bool flip_x{}, flip_y{}, quality{};
        PreviewReferenceMode mode{};
        Pixel color{};
        Homography warp{};
        std::optional<ExposureStyle> track;
        bool see_through{};
        int offset_x{}, offset_y{};
        bool operator==(const CompositeSource&) const = default;
    };
    struct CanvasComposition {
        std::vector<CompositeSource> sources, other_sources;
        ui::Picture other;
        DrawingId retain{};
        bool switching{};
        void clear() { *this = {}; }
    } composition;
    std::vector<Reference> other_exposures() const;
    void change_tracks(bool all, unsigned opacity, bool save);

    std::string preview_progress() const;
    std::vector<Reference> reference_targets() const;
    std::vector<ReferenceView> references();
    std::shared_ptr<struct PaintHistory> paint_history;
    void record_paint(DrawingKey, const Cached&, const Patch*);
    void replay_paint(DrawingKey, bool redo);
    void preview_paint_history(Cached&, std::span<const ReferenceView>);
    std::uint64_t paint_history_bytes() const;
    struct StrokeTile {
        std::shared_ptr<const TilePatch> source;
        RenderedArea view;
    };
    std::map<TileCoord, StrokeTile> stroke_tiles;
    std::size_t stamp_tiles{}, fixed_spans{}, moving_spans{}, submitted_packets{};
    ui::Picture patch;
    Rect patch_rect{};
    bool dragging{};
    bool capture_queued{};
    explicit App(Options);
    void start_translations();
    void switch_language(std::string);
    int run();
    void load(Project, bool recent_position = false);
    void open(fs::path, std::shared_ptr<void> lease = {}, CanvasTarget target = CanvasTarget::Current,
              std::shared_ptr<StarPackage> member = {}, std::uint64_t owner = 0);
    void new_from_clipboard();
    void insert_picture_layer(DrawingId, const std::string&, const DocumentData&);
    void request(DrawingId, bool urgent, bool thumbnail_only = false);
    void request(ProjectSession&, DrawingId, bool urgent, bool thumbnail_only);
    ui::Picture preview_hint(DrawingId, bool content = false, unsigned edge = 0);
    struct LayerTiles {
        std::uint64_t serial{};
        DrawingKey drawing{};
        std::map<std::size_t, ui::Picture> ready;
        std::set<std::size_t> wanted;
        struct Tile {
            std::uint64_t serial;
            DrawingKey drawing;
            std::size_t layer;
            bool crop;
            ui::Picture image;
        };
        std::future<Tile> pending;
        bool crop{};
    } layer_tiles;
    ui::Picture layer_tile(std::size_t);
    void poll_layer_tiles();
    struct LayerRead {
        std::uint64_t serial{};
        DrawingKey key{};
        std::uint64_t selection{};
        std::stop_source stop;
        std::future<RegionSelection> job;
        std::function<void()> next;
        std::string label;
        std::deque<std::pair<ui::Event, bool>> input;
    } layer_read;
    bool defer_layer_input(const ui::Event&, bool shortcut);
    void read_layer_region(std::size_t layer, std::uint64_t group, bool mask);
    void poll_layer_region();
    void pick_mask(ui::Id view, std::size_t layer, std::uint64_t group, bool toggle);
    std::function<bool(Clock::time_point)> sweep_layer_checks;
    void prefetch_drawings();
    void trim_thumbnails();
    void update_previews();
    PreviewUsage preview_usage() const;
    void preview_panel(ui::Rect);
    void set_canvas_antialias(bool);
    void keep_previews(bool all);
    void preview_gesture();
    void idle();
    std::string last_caption;
    std::string caption() const;
    void update_caption();
    void refresh(bool layout = true, bool repaint = true);
    void update_menus(ui::Rect safe);
    void menu_action(std::string_view);
    bool home_command(std::string_view) const;
    bool building_status{};
    void layout();
    void position_paper(ui::Rect);
    void paint(ui::Painter&, ui::Rect);
    void start_view(const ui::Event&, const ModifierRule*);
    void move_view(const ui::Event&);
    void pointer(const ui::Event&);
    void cancel(bool repaint = true);
    void close_drawing();
    void step(int);
    void move_frame(int);
    void activate(DrawingId);
    void seek(std::size_t);
    void queue_save(DrawingId, fs::path);
    void finish_saves();
    void export_png();
    struct ImageExport;
    std::shared_ptr<ImageExport> image_export;
    std::future<ui::Picture> image_preview_work;
    ui::MenuItem export_menu(bool ready) const;
    void export_action(std::string_view);
    void image_export_panel(ui::Rect);
    void poll_image_export();
    void publish_image();
    void export_interchange(std::string_view);
    void export_timeline(std::string_view);
    void save(bool save_as = false);
    Tool drawing_tool() const;
    void resolve_tool();
    void select_tool(Tool);
    bool supports(const Subtool&) const;
    std::optional<std::string_view> tool_choice(Tool, std::string_view id = {}) const;
    bool supports(Tool) const;
    bool supports_output(Tool, const Subtool* source = nullptr) const;
    void sheet_command(int);
    void sheet_file(bool exchange, bool preserve_template = true);
    void import_sheet_file(bool ats);
    void offer_mapping(bool explicit_request = false);
    void mapping_panel(ui::Rect);
    std::optional<DrawingId> adjacent(int direction) const;
    void initialize_window(ui::Window&);
    void report_panel(ui::Rect);
    void assignment_panel(ui::Rect);
    void controls_panel(ui::Rect);
    void place_control(const Control&, ui::Id&, ui::Id, float&, float);
    print::Editor printer;
    void open_print(bool manual);
    void print_dialog(ui::Rect);
    void print_start(bool pdf);
    void poll_print();
    void new_dialog();
    void select_reference();
    void check_references(fs::path add = {});
    void finish_references();
    DrawingId update_pin(DrawingId);
    void reference_panel(ui::Rect);
    void choose_plugins();
    void extension_panel(ui::Rect);
    void preferences(ui::Rect);
    bool claims_shortcut(ui::Key, unsigned);
    bool keyboard(const ui::Event&);
    bool close_requested();
    void message(std::string, bool announce = true);
    int command(unsigned);
    ui::Scene& scene() { return window->scene(); }
    void put(ui::Widget);
    struct SteppedField {
        ui::Id widget{}, panel{}, local{}, modal{};
        std::uint64_t project{};
        std::string name;
    };
    std::optional<SteppedField> stepped_field;
    void select_field_text(ui::Id);
    void label(ui::Id, ui::Id, ui::Rect, std::string, float size = ui::design::type.body.size,
               ui::Align align = ui::Align::Left);
    void button(ui::Id, ui::Id, ui::Rect, std::string, std::function<void()>, bool selected = false,
                bool enabled = true, std::string tip = {});
    void slider(ui::Id, ui::Id, ui::Rect, double lo, double hi, double value, std::function<void(double)>,
                bool enabled = true);
    void dropdown(ui::Id, ui::Id, ui::Rect, std::vector<std::string>, std::size_t, std::function<void(std::size_t)>,
                  bool flip_choices = false, bool enabled = true);
    void timing_settings(ui::Rect);
    void time_grid(ui::Rect);
    bool panel_hand(unsigned modifiers) const;
    void onion_controls(ui::Rect);
    void seek_grid(std::size_t next, bool final);
    bool register_onion(int sign, ui::Id input, ui::Id error);
    void onion_editor(ui::Rect);
    void set_onion(int n);
    void timing_command(bool add);
    void timeline(ui::Rect);
    void dock_workspace(ui::Rect);
    void float_controls(ui::Id root, ui::Id view, ui::Id node, float width, bool folded);
    void rotate_floating_panel(ui::Id view);
    void place_float(ui::DockLayout&, ui::Id root, ui::Rect);
    ui::Rect drag_bounds(ui::Rect, ui::Point minimum) const;
    void drag_hint();
    void bring_panels_home();
    void close_float(ui::Id);
    void dock_panel(const ui::DockCell&, int);
    void panel_rail(const ui::DockCell&, int);
    void dock_handle(ui::Widget, Grip, ui::Id view, ui::Id node, ui::Id floating);
    void drag_event(const ui::Event&, Grip, ui::Id view, ui::Id node, ui::Id floating);
    void drag_preview(ui::Point);
    void pin_window(ui::Id root);
    void fold(ui::Id node, ui::DockFold);
    void capture_scrolls();
    StudioLayout workspace_snapshot();
    void remember_layout();
    ui::MenuItem workspace_menu() const;
    void workspace_action(std::string_view);
    void save_workspace(WorkspaceAction, std::string);
    void workspace_prompt(ui::Rect);
    void workspace_options(ui::Rect);
    BarInteraction command_ui;
    void open_command_bar(BarTarget);
    void command_palette(ui::Rect);
    void command_overlay(ui::Rect);
    void command_editor_items();
    void index_bar_commands();
    std::vector<ui::MenuItem> menu_contents();
    BarInteraction::Choice describe_bar_item(const BarItem&) const;
    std::optional<BarInteraction::Spot> bar_spot(const BarInteraction::Drag&);
    void bar_cell(BarInteraction::Rail&, ui::Id, ui::Id, ui::Rect, std::size_t,
                  std::size_t color = BarInteraction::none);
    bool command_input(const ui::Event&);
    void update_bar_controls(Clock::time_point);
    void command_strip(BarTarget, ui::Id parent, ui::Rect, bool preview = false);
    ui::Id bar_scroller(BarInteraction::Rail&, ui::Id, ui::Rect, float total);
    void scroll_commands(ui::Id, float by);
    void turn_command_bar(ui::Id view);
    void bar_event(BarTarget, BarInteraction::Cell, BarItem, ui::Id, const ui::Event&, bool enabled = true);
    void bar_action(BarTarget, std::size_t, const BarItem&, ui::Id);
    void bar_drop(const BarInteraction::Drag&);
    void bar_context(BarTarget, std::size_t, ui::Id, ui::Point, std::size_t color = BarInteraction::none);
    void bar_group(ui::Rect);
    void bar_add(BarTarget, BarItem);
    void bar_changed(BarTarget);
    void bar_preview(ui::Painter&, ui::Rect, const BarItem&, ui::Color, float);
    void bar_ghost(ui::Painter&, ui::Id);
    bool can_fill_area() const;
    struct AreaFill {
        ProcessSettings settings;
        unsigned ink{}, custom{};
        float scroll{};
        AreaFill() {
            settings.input = Form::Lasso;
            settings.output = Output::Fill;
            settings.closed = ClosedTarget::Colors;
            settings.tolerance = 26;
            settings.color_margin = 10;
            settings.gap = 2;
            settings.corners = 0;
            settings.image_border = false;
            settings.anti_alias = false;
        }
    };
    std::optional<AreaFill> last_fill, fill_dialog;
    void fill_area(bool advanced);
    void submit_fill(const AreaFill&, bool advanced);
    void area_fill_panel(ui::Rect);
    void selection_commands(ui::Rect);
    void position_selection_commands();
    bool dismiss_command_ui();
    void choose_layout(StudioLayout);
    void change_timeline(bool);
    void workspace_dialog(ui::Rect);
    void panel_dialog(ui::Rect);
    void open_workspace();
    void show_panel(Panel, bool toggle = false);
    void duplicate_panel(ui::Id);
    void position_panel(ui::Id, std::size_t);
    void scroll_panel(ui::Id, float height, float step = 30);
    void sync_text(ui::Id, const std::string&);
    void sync_value(ui::Id, double);
    void redraw(ui::Id);
    void document_panel(ui::Rect);
    void color_wheel(ui::Rect);
    void color_channels(ui::Rect);
    Charts charts;
    void chart_panel(ui::Rect);
    void chart_file(bool save, fs::path path = {});
    void chart_close();
    void chart_extract();
    void chart_register();
    void chart_save_drafts();
    void chart_read_drafts();
    BatchPanel batch;
    void batch_panel(ui::Rect);
    void batch_lines_panel(float width, float& y);
    void open_batch(bool lines);
    void batch_file(bool save, fs::path path = {});
    void batch_start();
    void batch_apply();
    void poll_batch();
    bool record_fill(ui::Point);
    std::vector<DrawingId> chosen_range(std::size_t scope) const;
    void color_grid(ui::Rect, bool);
    void set_color(unsigned, bool remember = true);
    void request_shadow(bool manual = false, bool resume = false);
    void poll_shadows(ProjectSession&);
    void toggle_shadow_sync();
    bool shadow_waits_for_input() const;
    std::uint64_t mask_target{};
    fx::Target mask_effect;
    void edit_filter_mask(bool link);
    bool painting_mask(Tool) const;
    void appearance_controls(float, float&, bool);
    void layer_contents(ui::Rect, ui::Id, float, bool, bool);
    std::optional<MaskPicker> mask_picker;
    void choose_mask(fx::Target effect = {});
    void mask_dialog(ui::Rect);
    void poll_masks(ProjectSession&);
    void submit_mask(MaskEdit);
    void layer_group_bar(ui::Rect, ui::Id, float&);
    void layer_panel(ui::Rect);
    void inspector(ui::Rect, bool sheet);
    void properties(ui::Rect);
    struct PageImages {
        struct Entry {
            ui::Picture image;
            std::string error;
        };
        struct Pinch {
            ui::Id view;
            PagePose start;
            bool picture{};
        };
        // Only currently displayed pages need full-size pixels. One decode is
        // shared by the main sheet and any number of independent subviews.
        std::map<ui::Id, ui::Id> canvases;
        std::map<std::size_t, Entry> cache;
        std::optional<Pinch> pinch;
        std::uint64_t serial{}, loading_serial{};
        std::size_t loading_page{};
        std::future<media::ReferenceImage> loading;
    } page_images;
    void poll_sheet_images();
    bool touch_reference_image(const ui::TouchGesture&);
    void sheet_image_view(ui::Id view, ui::Id parent, ui::Rect);
    void change_sheet_image(ui::Id view, std::size_t page);
    void sheet_display(SheetDisplay);
    BrowserImages browser_images;
    BrowserRules picture_rules;
    std::optional<BrowserEditor> browser_editor;
    void browser_settings(ui::Rect);
    void open_browser_settings(ui::Id);
    void gallery_scope(ui::Id, bool nested, bool all_projects);
    std::string browser_scope(const BrowserView&) const;
    bool picture_browser(ui::Id, ui::Rect, bool, std::string&);
    void open_reference_folder(ui::Id);
    void import_reference_folder(ui::Id, fs::path, std::shared_ptr<void> lease = {});
    void detach_reference_views();
    void poll_picture_browser();
    void layer_bar(ui::Id, ui::Rect&);
    ui::Picture browser_source(ui::Id);
    void open_browser(ui::Id, bool);
    void choose_picture(ui::Id, const BrowserItem&);
    void organize_references(ui::Id, ui::Id, ui::Point, bool blank = false, std::optional<BrowserItem> item = {});
    void pick_library_root(bool copy);
    void browse_directory(ui::Id);
    void browse_group(ui::Id, const std::string&);
    void gallery_shelf(ui::Id, ui::Rect&, std::vector<BrowserImages::AlbumRow>);
    void album_context(ui::Id, ui::Id, ui::Point, const std::string&);
    bool place_in_album(ui::Id, ui::Point, std::span<const BrowserItem>, const BrowserItem&, bool final, bool copy);
    void gallery_menu_items(std::vector<ui::MenuItem>&, ui::Id);
    bool gallery_action(ui::Id, std::string_view);
    void edit_gallery_name(ui::Id, BrowserView::Edit, const std::string&, std::uint64_t = 0);
    void confirm_gallery_name(ui::Id);
    void refresh_gallery_views();
    void rename_gallery_rule(std::string from, std::string to);
    GalleryView gallery;
    void poll_gallery();
    void drop_file(ui::DroppedFile);
    enum class PickContent { Image, Images, Gallery, Document, Files, FilesAndFolders, Source };
    using PickHandler = std::function<void(fs::path, std::shared_ptr<void>, bool folder)>;
    struct ImageChooser {
        PickContent type;
        PickHandler handler;
        std::uint64_t serial;
        ui::Id anchor, surface;
        ui::Rect origin;
        bool dragging{}, inside{};
        std::string issue;
        std::vector<ui::PickedPhoto> pending;
        bool multiple() const;
        bool folders() const;
        bool pictures() const;
    };
    std::optional<ImageChooser> image_chooser;
    Clock::time_point drop_target_since{};
    void close_image_chooser();
    void choose_image(PickContent, PickHandler);
    void image_chooser_panel();
    void image_dialog(ui::Id);
    void image_selection(std::vector<ui::PickedPhoto>);
    void chooser_drop(ui::DroppedFile);
    void pick_layer_images();
#ifdef __ANDROID__
    std::shared_ptr<void> picker_workspace;
    void poll_image_selection();
#endif
    void open_reference_image(ui::Id, std::uint64_t replace = 0);
    void import_reference_image(ui::Id, fs::path, std::uint64_t, std::shared_ptr<void>);
    void gallery_menu(ui::Id, ui::Id, ui::Point, DrawingId drawing = 0);
    void subview_sheet(ui::Id, ui::Rect);
    ui::Picture subview_source(ui::Id, DrawingId);
    struct Replacement {
        std::string source, destination, notice;
        bool selected{};
        std::vector<DrawingId> drawings;
        std::future<std::unique_ptr<ColorReplaceTransaction>> job;
        std::unique_ptr<ColorReplaceTransaction> preview;
        std::stop_source cancel;
        std::size_t rule{};
        ColorReplaceRules rules;
        bool canceled{};
    };
    std::optional<Replacement> replacement;
    void open_replace();
    void replace_dialog(ui::Rect);
    void replace_select(std::size_t);
    void replace_file(bool save);
    void publish_replacement();
    void replace_preview();
    void poll_replace();
    void subview_panel(ui::Rect, bool navigator);
    void icon(ui::Id, ui::Id, ui::Rect, Glyph, std::string, std::function<void()>, bool selected = false,
              bool enabled = true, float size = 18);
    void pick_file(bool);
    void reset_view();
    void zoom_at(ui::Point, double factor);
    void rotate(double);
    void mirror(bool);
    std::unique_ptr<media::Player> player;
    std::shared_ptr<const media::VideoFrames> video_frame, pending_video;
    struct VideoCrop {
        std::weak_ptr<const ui::Image> source;
        Homography placement;
        Rect bounds;
        ui::Picture texture;
    };
    std::map<std::uint64_t, VideoCrop> video_crops;
    std::string media_error;
    struct MediaEditor {
        std::optional<MediaClip> draft;
        std::uint64_t serial{};
        std::string start, trim, sound, volume, notice;
        bool importing{}, relink{};
        std::future<MediaClip> importing_file;
    } media_editor;
    struct MediaDrag {
        ui::Id control{};
        std::uint64_t id{};
        bool sound{};
        float axis{};
        int start{};
        bool moved{};
        float across{};
        std::size_t page{};
        bool scrolling{};
    };
    std::optional<MediaDrag> media_drag;
    void open_media(std::uint64_t id = 0);
    void pick_media(fs::path file = {}, bool relink = false);
    void media_dialog(ui::Rect);
    void media_draft(MediaClip);
    void media_change();
    void restore_local_media(Project&);
    bool remember_local_media(MediaClip&, const MediaClip*);
    void toggle_media_lock(std::uint64_t);
    void poll_media();
    void apply_media_draft();
    std::size_t media_lane_count() const;
    bool media_open{};
    bool media_underlay() const;
    std::optional<MediaClip> native_audio() const;
    bool matches_video(const std::shared_ptr<const media::VideoFrames>&, std::size_t) const;
    bool accept_motion_video(std::size_t);
    bool media_ready() const;
    void media_tick();
    void apply_media(std::span<PreviewPixel>, Rect, std::span<const MediaClip> tracks);
    void apply_media(std::span<PreviewPixel> pixels, Rect region) { apply_media(pixels, region, preview_media()); }
    std::optional<PreviewPixel> canvas_background() const;
    void paint_footage(ui::Painter&, int width, int height, const ProjectedCanvas* workspace = nullptr);
    void motion_toggle();
    void start_clock();
    void pause_at(std::optional<std::size_t>);
    void motion_stop();
    struct PlaybackIcons {
        unsigned frame{};
        Clock::time_point next{Clock::time_point::max()};
        std::vector<ui::Id> controls;
    } paper_loop;
    void playback_icon(ui::Painter&, ui::Rect, ui::Color, float size, bool action = true) const;
    void advance_playback_icons(Clock::time_point);
    void motion_tick();
    void motion_start(bool play = true, std::optional<PlaybackPreset> preset = {},
                      std::optional<std::size_t> resume = {});
    void quick_motion(std::size_t);
    void store_motion();
    void load_motion(std::size_t);
    void preview_cel();
    void motion_seek(std::size_t);
    void motion_panel(ui::Rect);
    void open_motion_options();
    void motion_paint(ui::Painter&, ui::Rect);
    void motion_step(int, bool);
    bool profile_key(const ui::Event&);
    bool request_cancel();
    std::size_t last_light_index{};
    void shortcut_panel(ui::Rect);
    void return_preview();
    void activate_page(DrawingId);
    void cycle_reference(int);
    bool edit_command(std::string_view);
    std::shared_ptr<const SelectionCopyPacket> clipboard;
    std::uint64_t clipboard_at_copy{};
    bool show_selection{true};
    struct Alignment {
        DrawingId target{};
        std::array<ReferenceKey, 2> refs{};
        bool four{}, choosing{};
        std::array<ReferenceKey, 2> chosen{};
        bool ready() const { return !choosing && (!four || count == 4); }
        std::array<ContinuousViewPoint, 4> points{};
        std::array<ReferencePose, 2> poses{};
        std::size_t count{};
        struct Drag {
            std::size_t point{};
            ui::Point start;
            ContinuousViewPoint source;
            std::array<ReferencePose, 2> frozen;
        };
        std::optional<Drag> drag;
        unsigned selected{};
        float zoom{1};
        ui::Point pan{};
        std::optional<ui::Point> panning;
        std::array<ReferencePose, 2> previous{};
        std::string numerator{"1"}, denominator{"2"}, notice;
    };
    std::optional<Alignment> alignment;
    void prepare_alignment();
    void alignment_settings(ui::Rect);
    void apply_paper_alignment();
    void anchor_grid(ui::Id first, ui::Id parent, ui::Rect, std::optional<PaperAnchor>, std::string_view,
                     std::function<void(PaperAnchor)>);
    void align_reference(PaperAnchor);
    void alignment_ratios(ui::Rect, bool quick);
    void alignment_choices(ui::Rect);
    void current_alignment(ui::Rect);
    void reference_linear(DrawingId, double scale, double angle);
    void start_alignment();
    void commit_alignment();
    void alignment_dialog(ui::Rect);
    void alignment_preview();
    std::array<ReferenceKey, 2> alignment_pair() const;
    std::optional<DrawingId> moving_reference;
    std::vector<Reference> drag_references;
    std::vector<Reference> reference_group() const;
    void check_light(const Reference&);
    void select_light_row(const Reference&, unsigned, ui::Id view, bool checkbox);
    void forget_light_checks();
    void transform_lights(const Reference&, double, double);

    void toggle_page_others();
    void light_page(std::size_t, bool temporary);
    void local_pointer(const ui::Event&, ui::Point, bool);
    void paint_helpers(ui::Painter&);
    void cancel_helpers();
    void draw_rulers(ui::Painter&, ui::Rect);
    void sheet_inspector(float width, float& y);
    void drawing_inspector(ui::Rect bounds, float& y);
    void sync_inspection(bool temporary = false);
    bool inspection_editable() const;
    void inspect_pointer(ui::Input, ContinuousViewPoint, float scale);
    bool pick_vector_owner(Tool, ui::Point, float scale, const Subtool&);
    void edit_inspection(brush::NativeStroke, std::string label, std::string preset = {}, PointEdit point = {});
    Output point_operation() const;
    void adjust_inspection_width(bool node, double amount);
    void inspect_at(ContinuousViewPoint);
    void inspection_panel(float width, float& y);
    void paint_inspection(ui::Painter&, float scale);
    void tool_options(Tool, float width, float& y);
    void correction_options(Tool, float width, float& y, Subtool*);
    void save_correction_options();
    void size_units(Tool, float, float&);
    struct CorrectionOutline;
    std::shared_ptr<CorrectionOutline> correction;
    bool correction_input(const ui::Event&, ui::Point);
    void paint_correction(ui::Painter&);
    bool polygon_pending() const;
    void back_polygon();
    void finish_polygon();
    void swatches(float width, float& y);
    void film(ui::Rect);
    void tools(ui::Rect);
    void header(ui::Rect);
    void plugin_controls(unsigned, ui::Id parent, float& y, float width);
};
enum : ui::Id {
    Workspace = 1,
    Canvas = 2,
    Top = 3,
    Tools = 4,
    Inspector = 5,
    Film = 6,
    Timeline = 7,
    MemoryUsage = 24311,
    Status = 8,
    Info = 9,
    Progress = 10,
    EditCell = 11,
    Dlg = 12,
    Flip = 14,
    ZoomLabel = 15,
    InspectorBody = 16,
    ToolsBody = 17,
    PropertyBody = 18,
    SizeLock = 26818,
    LibrarySizeLock = 26819,
    PropertyRoot = 19,
    Subview = 20,
    SubviewImage = 21,
    LayersPanel = 22,
    ColorTarget = 23,
    ColorFields = 24,
    DocTabs = 25,
    Manager = 26,
    DockGhost = 27,
    DrawingRoot = 28,
    SheetRoot = 29,
    ToolStart = 30,
    PanelTab = 750,
    PanelMore = 751,
    PanelClose = 752,
    PanelCollapse = 753,
    PanelScroll = 754,
    NavigatorImage = 755,
    PanelPin = 756,
    PanelSizer = 757,
    PanelOrientation = 758,
    TimelineMode = 27901,
    TimelineApply = 27903,
    TimelineChoice = 27981,
    TimelineCreate = 27983,
    ColorMode = 980,
    ColorInk = 981,
    ColorSliders = 12000,
    LiquidRing = 14500,
    TopMenu = 14501,
    LiquidMenu = 14502,
    LiquidExit = 14503,
    LiquidEnter = 14599,
    LiquidGroup = 14504,
    LiquidToast = 14505,
    FileMode = 23700,
    FileArea = 23701,
    FileList = 23702,
    FileRows = 23703,
    FileRoot = 23704,
    FileParent = 23705,
    FileReload = 23706,
    FileNew = 23707,
    FileChoose = 23708,
    FileChange = 23709,
    FileOpen = 23710,
    FileName = 23711,
    FileConfirm = 23712,
    FileSkip = 23713,
    FileReplace = 23714,
    FileDone = 23715,
    FileCancel = 23716,
    FileLabel = 23717,
    FileSplit = 23720,
    FileDelete = 23721,
    FilePath = 23722,
    FileDragHint = 23723,
    FileListRight = 23724,
    FileRowsRight = 23725,
    FilePathRight = 23726,
    FileRootRight = 23727,
    FileParentRight = 23728,
    FilePathScroll = 23729,
    FilePathScrollRight = 23730,
    FileUnlink = 23731,
    FileUnlinkInfo = 23732,
    FileRename = 23733,
    RenameMode = 23734,
    RenameMatch = 23735,
    RenameText = 23736,
    RenameNumbers = 23737,
    RenameStart = 23738,
    RenameStep = 23739,
    RenameDigits = 23740,
    RenameFrom = 23741,
    RenameTo = 23742,
    RenameRun = 23743,
    RenamePosition = 23744,
    RenameScroll = 23745,
    RenamePreviewRows = 23746,
    RenameStatus = 23747,
    RenameFields = 23748,
    RenameIndividual = 23749,
    RenameReset = 23750,
    RenameClearIndividual = 23751,
    RenameFinish = 23752,
    RenameDelivery = 23753,
    FileExternal = 23754,
    FileExternalRight = 23755,
    FileProject = 23756,
    HomeFiles = 23757,
    HomeClipboard = 23758,
    TimelinePaper = 23759,
    TimelinePaperLabel = 23760,
    TimelinePaperEye = 23761,
    TimelinePaperOpacity = 23762,
    TimelinePaperPercent = 23763,
    ClipFolderList = 39601,
    ClipFolderRows = 39602,
    ClipFolderSource = 39603,
    ClipFolderExpand = 39604,
    ClipFolderTitle = 39605,
    ClipFolderDetail = 39606,
    SheetCancelExposure = 15041,
    ChooseBackdrop = 28900,
    ClearBackdrop = 28901,
    BackdropOpacity = 28902,
    BackdropInfo = 28903,
    SheetTone = 28904,
    SheetHex = 28905,
    SheetPaperPreview = 28906,
    SheetColorError = 28907,
    SheetRed = 28908,
    SheetGreen = 28909,
    SheetBlue = 28910,
    SheetSwatches = 28911,
    BackdropAdjust,
    BackdropCrop,
    BackdropBlur,
    BackdropTint,
    BackdropColor,
    BackdropZoom,
    BackdropReset,
    BackdropAccept,
    BackdropCancel,
    BackdropClose,
    BackdropPanel,
    BackdropMain,
    BackdropError,
    LockOrientation,
    DarkGlassRGB,
    LightGlassRGB,
    DarkGlassAlpha,
    LightGlassAlpha,
    GlassError,
    FilmSizeMenu,
    TracePreset,
    TracePrior,
    TraceAdd,
    TraceDelete,
    TraceEdit,
    TraceApply,
    TracePaletteAdd,
    TracePaletteRemove,
    TraceBody,
    TracePrev,
    TraceNext,
    TraceChooser,
    TraceMain,
    TraceDefault,
    TracePreview,
    TraceMore,
    CompactHomeOrb,
    FilmPreviewSize,
    FilmCrop,
    LayerPreviewSize,
    LayerCrop,
    TimelinePreviewSize,
    TimelineCrop,
    GalleryPreviewSize,
    GalleryCrop,
    SaveWarningClose = 28960,
    SaveRetry,
    SaveBackup,
    SaveElsewhere,
    SaveForce,
    SaveAuthorize,
    SaveConfirmed,
    SaveBack,
    PluginManagerList = 42000,
    PluginManagerDetails,
    PluginManagerSearch,
    PluginManagerState,
    PluginManagerSort,
    PluginManagerReverse,
    PluginManagerFilter,
    PluginManagerImport,
    PluginManagerEnable,
    PluginManagerDisable,
    PluginManagerApply,
    PluginManagerRemove,
    PluginManagerCheckAll,
    PluginManagerPending,
    PluginManagerRelated,
    PluginManagerTrust,
    PluginManagerBackupOne,
    PluginManagerBackupAll,
    PluginManagerConfigOne,
    PluginManagerConfigAll,
    PluginManagerUse,
    PluginManagerKeep,
    PluginManagerSkip,
    PluginManagerUndo,
    PluginManagerRestoreSettings,
    PluginManagerNotice,
    PluginManagerReview,
    PluginManagerDeselect,
    PluginManagerReset,
    PluginManagerBatch,
    PluginManagerSelectedRestore,
    PluginManagerSettings,
    PluginManagerBackup,
    PluginManagerRestore,
    PluginManagerVerify,
    PluginManagerFolder,
    PluginManagerDetailsBack,
    PluginManagerFilterOK,
    PluginManagerFilterCancel,
    PluginManagerInclude,
    PluginManagerExclude,
    PluginManagerIncludeTags,
    PluginManagerIncludeAuthors,
    PluginManagerExcludeTags,
    PluginManagerExcludeAuthors,
    PluginManagerTags,
    PluginManagerTagEntry,
    PluginManagerTagAdd,
    PluginManagerDiscard,
    PluginManagerContinue,
    PluginManagerHeader = 42100,
    PluginManagerCloseFolder = PluginManagerHeader + 7,
    PluginManagerScrollX,
    PluginManagerHeaderClip,
    PluginManagerDetailOpen,
    PluginManagerFilterStatus,
    PluginManagerTagReset,
    PluginManagerTagSave,
    PluginManagerActions,
    HomePlugins,
    PluginManagerDivider = 42140,
    SettingsEnvironment = 41950,
    SettingsPlugins,
#ifdef RETAS_MOBILE
    SettingsBody = Dlg,
#else
    SettingsBody,
#endif
    SettingsPluginList = 41953,
    SettingsPluginContent,
    SettingsPluginReset,
    SettingsPluginCancel,
    SettingsPluginManager,
    SettingsPluginSearch,
    SettingsPluginNotice,
    SettingsClose = 29000,
    SettingsPrompt,
    SettingsPromptClose,
    SettingsSave,
    SettingsOnce,
    SettingsDiscard,
    FilmMultiple = 21015,
    FilmCompletion = 21016,
    FilmReverse = 18628,
    FilmAddTrack,
    TimelineAddTrack,
    SheetAddTrack,
    TrackNameTitle,
    TrackNameField,
    TrackNameError,
    TrackNameCancel,
    TrackNameApply,
    CanvasCompletion = 21014,
    HomeButton = 21013,
    SheetCanvas = 15000,
    SheetGrid = 15001,
    SheetEntry = 15002,
    SheetToggle = 15003,
    CompactExport = 192,
    ProjectMenu = 15004,
    SheetNotice = 15005,
    ThumbStart = 1000,
    TrackDisplay = 20606,
    TimelineBackground = 20607,
    TrackDisplayInSettings = 20609,
    FilterFlyout = 42700,
    FilterAdd,
    FilterCancel,
    FilterApply,
    FilterPreview,
    FilterList,
    FilterInfo,
    FilterCurve,
    FilterPicker,
    FilterRemovePoint,
    FilterAddPoint,
    FilterPaintMask,
    FilterLinkMask,
    FilterClearMask,
    FilterMaskToggle,
    FilterMaskInvert,
    FilterStackRow = 42800,
    FilterParam = 42832,
    TrackFlyout = 25000,
    TrackFlyoutClose,
    TrackFlyoutReset,
    TrackFlyoutScroll,
    TrackFlyoutTitle,
    TrackFlyoutHint,
    TrackFlyoutAll,
    TrackFlyoutMaster,
    TrackFlyoutMasterValue,
    TrackFlyoutBackground,
    TrackFlyoutSwatches,
    TrackRestoreOrder,
    TrackFlyoutRow = 25100,
    TrackFlyoutStride = 10,
    TimeStart = 100000,
    SheetOriginal = 23100,
    SheetCompare = 23101,
    SubviewGrid = 23102,
    SubviewOriginal = 23103,
    SheetImageBox = 23120,
    SubviewSheetBox = 23140,
    BrowserHost = 23200,
    BrowserGrid = 23201,
    BrowserFolders = 23202,
    BrowserImport = 23203,
    BrowserOrganize = 23204,
    BrowserScale = 23205,
    BrowserName = 23206,
    BrowserConfirm = 23207,
    BrowserBack = 23208,
    BrowserToggle = 23209,
    BrowserOpen = 23210,
    BrowserLayers = 23212,
    BrowserPreviousLayer = 23213,
    BrowserNextLayer = 23214,
    BrowserImportClip = 23215,
    BrowserLayerHost = 23216,
    BrowserLayerTree = 23217,
    ImageFlyout = 32500,
    ImageDrop,
    ImageFiles,
    ImagePhotos,
    ImageFolder,
    ImageClose,
    ImageTitle,
    ImageHighlight,
    LayerImport,
    BrowserRulesButton = 23218,
    BrowserRuleOrder,
    BrowserRuleReverse,
    BrowserRuleInherit,
    BrowserRulePrefix,
    BrowserRuleSuffix,
    BrowserRuleContains,
    BrowserRuleFollow,
    BrowserRuleReset,
    BrowserRuleApply,
    BrowserRuleCancel,
    BrowserRuleClear,
    BrowserRuleBody,
    BrowserRuleGlobal,
    BrowserRuleNested,
    BrowserRuleProjects,
    BrowserRuleCurrent,
    BrowserRuleAll,
    DocumentIndependent = 20306,
    DocumentMerge,
    DocumentTabBar,
    DocumentDetach,
    DocumentCloseView,
    BrowserScrub = 23240,
    BrowserTimePage,
    BrowserTimeReadout,
    BrowserFilter,
    StageSelect = 35700,
    StageListLeft,
    StageListRight,
    StageRowsLeft,
    StageRowsRight,
    StageAll,
    StageNone,
    StageRestore,
    StageAccept,
    StageCancel,
    StageTags,
    StageFolders,
    StageTitle,
    StageIncluded,
    StageControls,
    StageManage,
    StageTool,
    StageCurve,
    StageGate,
    StageName,
    StageAxisChoice,
    StageApply,
    StageCancelEdit,
    StageKey,
    StageInterpolation,
    StageAutoKey,
    StagePrevious,
    StageNext,
    StageFrame,
    StageFrameReadout,
    StagePose,
    StageCamera,
    StageGrouping,
    StageGraph,
    StageRevert,
    StageRedo,
    StageApplyCamera,
    StageValue = 35800,
    DynamicStart = ui::Id{1} << 32,
    BrowserShelfHost = 31180,
    BrowserShelf,
    BrowserShelfButton,
    BrowserLocal,
    BrowserHome,
    BrowserResetHome,
    BrowserApplyName,
    ColorChooser = 31200,
    ColorPickBody = 31210,
    ColorPickHex,
    ColorPickDial,
    ColorPickOld,
    ColorPickNotice,
    ColorPickInk,
    ColorPickCancel,
    ColorPickOK,
    ColorPickRGB = 31220,
    ColorPickSheet = 31230,
    ColorPickDark,
    ColorPickLight,
    ColorPickOverlay,
    ColorPickTrace,
    ColorPickPaper,
    ColorPickStop,
    ModalStart = 300000
};
}  // namespace retas::studio
