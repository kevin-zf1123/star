#pragma once
#include "retas/stylos_line_push.hpp"
#include "retas/line_curve_tool.hpp"
#include "retas/gradation_tool.hpp"
#include "retas/polyline_tool.hpp"
#include "retas/stamp_tool.hpp"
#include "retas/shape_tool.hpp"
#include "retas/pressure_setting.hpp"
#include <array>
#include "retas/fill.hpp"
#include "retas/mask_geometry.hpp"
#include "retas/operations.hpp"
#include "retas/selection_tools.hpp"
#include "retas/selection_wand.hpp"
#include "retas/selection_trace.hpp"
#include "retas/raster_stroke.hpp"
#include "retas/eraser_stroke.hpp"
#include "retas/line_color.hpp"
#include "retas/line_volume.hpp"
#include "retas/joint_line.hpp"
#include "retas/line_smooth_tool_preferences.hpp"
#include "retas/spuit.hpp"
#include "retas/preview.hpp"
#include "retas/light_table.hpp"
#include "retas/layer_move.hpp"
#include "retas/snap.hpp"
#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QSize>
#include <QTransform>
#include <QWidget>
#include <functional>
#include <unordered_map>
#include <vector>

class QPainter;
class QTimer;

namespace paintman {
QImage display_image(const retas::Raster& image);
retas::Raster import_image(const QImage& image,double dpi=144.0);
struct LightTableRenderItem;
class LightTableModel;
struct ZoomOptions {
    bool mode{true};
    bool drag{};
    bool snap{};
};
class Canvas : public QWidget {
    struct TextViewSession;
    std::shared_ptr<TextViewSession> text_session_;
    bool text_modal_{};
    void begin_text(QPointF,Qt::KeyboardModifiers);
    void move_text(QPointF,Qt::KeyboardModifiers);
    void finish_text(QPointF,Qt::KeyboardModifiers);
    void edit_text_dialog(bool creating);
    std::shared_ptr<retas::Document> text_gesture_document() const;
    void cancel_text();
    void paint_text_handles(QPainter&);
    struct LightMoveSession;
    std::shared_ptr<LightMoveSession> light_move_session_;
    void begin_light_move(QPointF);
    void move_light_move(QPointF,Qt::KeyboardModifiers);
    void finish_light_move();
    void paint_light_move(QPainter&);
    void nudge_light_move(int,int);
    struct FillPreviewSegment {
        QPointF from;
        QPointF to;
        qreal from_width{};
        qreal to_width{};
    };
    struct FilterToolSession {
        std::string tool,selected_tool;
        std::shared_ptr<retas::Document> owner;
        std::uint64_t generation{},selection_generation{};
        int layer{},plane{},depth{},mode{},pen_type{};
        std::uint64_t attached_generation{};
        std::shared_ptr<const retas::AttachedTemporaryLayers> cleared;
        std::uint32_t family{};
        QPoint origin;
        QSize target_size,viewport_size;
        double resolution{},width{};
        bool pressure{};
        bool pointer_down{};
        retas::JointLineSettings joint_line;
        bool joint_line_metric{},stylos_drawing_range{};
        bool rotated_rectangle{};
        QPointF anchor,tip;
        std::vector<QPointF> points;
        QTransform viewport;
        std::optional<retas::Rect> selection;
        retas::RegionSelection selection_state;
        retas::BinaryMask mask;
        std::optional<retas::StylosRangeBrush> stylos_brush;
        QPoint temporary_origin;
        std::shared_ptr<retas::Raster> stamp_backing;
        QRect stamp_damage;
        QRect bounds;
        std::vector<FillPreviewSegment> preview;
    };
    std::shared_ptr<FilterToolSession> filter_tool_session_;
    struct LassoSession {
        std::string tool{"SLLA"};
        std::shared_ptr<retas::Document> owner;
        std::uint64_t generation{},selection_generation{};
        retas::RegionSelection selection;
        retas::SelectLassoSettings settings;
        retas::SelectionCombine combine{retas::SelectionCombine::Replace};
        int page_width{},page_height{};
        double dpi{};
        QTransform viewport;
        QSize viewport_size;
        std::vector<QPointF> points;
        QPointF tip,move_anchor,move_previous;
        std::optional<retas::NativePointMap> move_mapper;
        QPoint drawable_origin;
        std::shared_ptr<const retas::FloatingSelection> floating;
        std::uint64_t floating_generation{};
        bool moving_image{};
        bool moving{},pointer_down{},freehand{},shift_latched{},alt_latched{};
    };
    std::optional<LassoSession> lasso_session_;
    struct RectSession {
        std::shared_ptr<retas::Document> owner;
        std::uint64_t generation{},selection_generation{};
        retas::RegionSelection selection;
        retas::SelectRectSettings settings;
        retas::SelectionCombine combine{};
        QTransform viewport;QSize viewport_size;
        QPointF anchor,tip,center,radii;
        float base_angle{},angle{};bool rotating{},latched{},shift_latched{};
    };
    std::optional<RectSession> rect_session_;
    bool rect_target_matches() const;
    void begin_rect(QPointF,Qt::KeyboardModifiers);
    void move_rect(QPointF,Qt::KeyboardModifiers);
    void finish_rect(QPointF,Qt::KeyboardModifiers);
    void commit_rect();
    void paint_rect_preview(QPainter&);
    int selection_view_degrees_{};
    bool selection_view_mirror_x_{},selection_view_mirror_y_{};
    std::optional<retas::RegionSelection> selection_outline_key_;
    QTransform selection_outline_view_;
    QRect selection_outline_viewport_;
    QImage selection_outline_;
    void paint_region_selection(QPainter&);

    bool lasso_target_matches() const;
    bool lasso_owns_selection() const noexcept;
    void move_lasso_selection(QPointF,Qt::KeyboardModifiers,bool final);
    void end_lasso_move() noexcept;
    void refresh_lasso_mode(Qt::KeyboardModifiers);
    QPointF lasso_point(QPointF,Qt::KeyboardModifiers) const;
    bool append_lasso_point(QPointF,Qt::KeyboardModifiers,bool close_near_start);
    void begin_lasso(QPointF,Qt::KeyboardModifiers,bool double_click=false,bool settled=false);
    void begin_wand(QPointF,Qt::KeyboardModifiers);
    struct TraceViewSession;
    std::shared_ptr<TraceViewSession> trace_session_;
    bool trace_target_matches() const;
    std::shared_ptr<retas::Document> trace_gesture_document() const;
    retas::Point trace_point(QPointF) const;
    void begin_trace(QPointF,qreal,Qt::KeyboardModifiers);
    void move_trace(QPointF,qreal);
    void finish_trace(QPointF,qreal);
    void cancel_trace();
    void paint_trace_preview(QPainter&);
    struct WandNudgeSession;
    std::shared_ptr<WandNudgeSession> wand_nudge_session_;
    void nudge_wand(int dx,int dy);
    void finish_wand_nudge();
    struct RasterStrokeViewSession;
    std::shared_ptr<RasterStrokeViewSession> raster_stroke_session_;
    bool raster_stroke_target_matches() const;
    void begin_raster_stroke(QPointF,qreal,Qt::KeyboardModifiers,int detail_target=-1);
    bool move_raster_stroke(QPointF,qreal);
    void finish_raster_stroke(QPointF,qreal);
    void cancel_raster_stroke();
    void detach_raster_stroke_temporaries() noexcept;
    void preview_raster_stroke();
    void move_lasso(QPointF,Qt::KeyboardModifiers);
    void finish_lasso(QPointF,Qt::KeyboardModifiers);
    void back_lasso_point();
    void commit_lasso();

    struct SpuitSession {std::shared_ptr<retas::Document> owner;std::string tool;bool borrowed{};};
    std::optional<SpuitSession> spuit_session_;
    std::uint64_t spuit_serial_{};
    struct LayerMoveSession {
        QTransform transform,inverse;
        QSize viewport_size;
        QPoint drawable_origin;
        std::optional<retas::NativeViewport> native_viewport;
        std::vector<std::size_t> selected;
        std::shared_ptr<retas::LayerMovePhase> phase;
        std::uint64_t phase_revision{};
        retas::LayerMoveTarget target{retas::LayerMoveTarget::SelectedLayers};
        std::optional<retas::GridState> grid_before,grid_expected;
        std::optional<retas::GuideState> guide_before,guide_expected;
        std::uint64_t guide_generation{};
        std::optional<std::shared_ptr<const retas::AttachedTemporaryLayers>> attached_before;
        std::uint64_t attached_generation{};
        bool keyboard{},changed{};
        int axis{};
        retas::ViewPoint map(retas::ViewPoint point) const;
    };
    std::optional<LayerMoveSession> layer_move_session_;
    struct GuideCreateSession {
        std::shared_ptr<retas::Document> owner;
        std::uint64_t generation{},guide_generation{};
        QTransform transform,inverse;
        QRect drawable;
        std::optional<retas::NativePointMap> mapper;
        std::size_t original_count{};
        int orientation{};
        bool appended{};
        retas::GuideRecord expected;
        retas::ViewPoint map(retas::ViewPoint raw) const;
    };
    std::optional<GuideCreateSession> guide_create_session_;
    struct GuideEditSession {
        std::shared_ptr<retas::Document> owner;
        std::uint64_t generation{},guide_generation{};
        QTransform transform,inverse;
        QRect drawable;
        std::optional<retas::NativePointMap> mapper;
        retas::ViewPoint press;
        std::size_t index{},count{};
        retas::GuideRecord original,expected;
        std::vector<retas::GuideSnapshot> pending;
        bool moved{};
        retas::ViewPoint map(retas::ViewPoint raw) const;
    };
    std::optional<GuideEditSession> guide_edit_session_;
    bool begin_guide_edit(QPointF point);
    void move_guide_edit(QPointF point);
    void finish_guide_edit(QPointF point);
    bool guide_edit_owned() const noexcept;
    bool guide_edit_target_matches() const;
    bool rollback_guide_edit() noexcept;
    void notify_guide_edit(bool context);
    bool begin_guide_create(QPointF point);
    void move_guide_create(QPointF point);
    void finish_guide_create(QPointF point);
    bool guide_create_owned() const noexcept;
    bool guide_create_target_matches() const;
    bool rollback_guide_create() noexcept;
    static void redraw_guide_views(const std::shared_ptr<retas::Document>&) noexcept;
    std::uint64_t grid_visibility_revision_{};
    std::uint64_t guide_visibility_revision_{};
    std::uint64_t measure_visibility_revision_{};
    bool measure_visible_{};
    std::uint64_t guide_color_{0xffffc8c864640000ull};
    QPointF viewport_origin(double zoom) const;
    retas::NativeViewOrientation native_view_orientation() const;
    std::optional<retas::NativeViewport> native_viewport_projection() const;
    void rollback_guide_move() noexcept;
    bool guide_move_owned() const noexcept;
    bool settle_other_views(bool shared_phase=false);
    bool settle_floating_content();
    bool settle_layer_move_view_change();
    bool layer_move_target_matches() const;
    bool begin_layer_move(QPointF point,bool keyboard);
    void move_layers(retas::ViewPoint point,bool constrain);
    void finish_layer_move();
    void nudge_layers(QKeyEvent*);
    void sample_spuit(QPointF point,Qt::KeyboardModifiers modifiers);
    void end_spuit();
    std::array<std::uint64_t,7> filter_settings_serial_{};
    retas::FilterToolRangeSettings filter_tool_range(const std::string& tool) const;
    bool filter_tool_target_supported(const std::string& tool) const;
    void detach_filter_temporary() noexcept;
    bool change_filter_tool_mode(const std::string& tag,int pen_type);
    bool filter_tool_target_matches() const;
    void begin_filter_tool(QPointF point,qreal pressure,Qt::KeyboardModifiers modifiers,const std::string& tool);
    bool stylos_angle_shift(Qt::KeyboardModifiers) const;
    QPointF filter_tool_polygon_point(QPointF point,Qt::KeyboardModifiers modifiers) const;
    bool append_filter_tool_point(QPointF point,Qt::KeyboardModifiers modifiers);
    void continue_filter_tool(QPointF point,Qt::KeyboardModifiers modifiers,bool double_click=false);
    void back_filter_tool_point();
    void add_filter_tool_segment(QPointF from,QPointF to,qreal from_pressure,qreal to_pressure,bool release=false);
    void finish_filter_tool(QPointF point,qreal pressure,Qt::KeyboardModifiers modifiers);
    void commit_filter_tool(QPointF point,qreal pressure,Qt::KeyboardModifiers modifiers);
    bool drawing_{},panning_{},zooming_{};
    bool space_hand_down_{};
    struct DrawingCursor {
        std::optional<QPoint> position;
        Qt::KeyboardModifiers modifiers{};
        bool enabled{},hide_on_draw{},metric{},square{};
        int diameter{-1},pen_px{5};
        double pen_mm{.5};
        QRect damage;
    } drawing_cursor_;
    void position_drawing_cursor(std::optional<QPoint>,Qt::KeyboardModifiers);
    void update_drawing_cursor(bool invalidate=true);
    void paint_drawing_cursor(QPainter&) const;
    Qt::MouseButton pan_button_{Qt::NoButton};
    std::optional<retas::NativeViewport> pan_projection_;
    QPointF drag_pan(QPointF) const;
    void finish_pan(QPointF);
    bool zoom_direction_in_{true};
    bool tablet_active_{},tablet_eraser_tip_{},stylos_left_option_{},stylos_left_shift_{};
    std::string pointer_tool(Qt::KeyboardModifiers) const;
    bool spread_fill_active_{};
    bool spread_fill_pending_{};
    bool spread_fill_changed_{};
    bool color_check_{};
    bool paint_check_rgb_{true};
    qreal last_tablet_pressure_{1};
    qreal previous_pressure_{1};
    QPointF previous_,start_,pan_start_,pan_before_;
    QPointF zoom_start_,zoom_current_;
    struct GestureBaseline {
        std::shared_ptr<retas::Document> owner;
        std::uint64_t generation{};
        retas::DocumentData data;
        std::uint64_t selection_generation{};
    };
    std::optional<GestureBaseline> before_;
    std::optional<retas::Rect> rectangle_selection_preview_;
    static void redraw_selection_views(const std::shared_ptr<retas::Document>&) noexcept;
    static void refresh_content_views(const std::shared_ptr<retas::Document>&);
    static void refresh_content_region_views(const std::shared_ptr<retas::Document>&,QRect,Canvas* except);
    bool baseline_current() const;
    std::shared_ptr<retas::Document> fill_document_;
    QImage cached_;
    QImage color_check_cached_;
    QImage color_check_source_cached_,preview_layers_;
    std::optional<retas::PreviewScene> preview_scene_;
    std::shared_ptr<const retas::FloatingPreview> floating_preview_;
    std::shared_ptr<const retas::FloatingSelection> floating_preview_key_;
    std::weak_ptr<retas::Document> preview_owner_;
    double preview_dpi_{};
    std::uint64_t preview_serial_{};
    struct PreviewCandidate {
        QImage normal,layers,check_source,check;
        QImage write_normal,write_layers,write_check_source,write_check;
        bool write_prepared{};
        std::optional<retas::PreviewScene> scene;
        std::shared_ptr<const retas::FloatingPreview> helper;
        std::shared_ptr<const retas::FloatingSelection> key;
        QRect region;
    };
    PreviewCandidate prepare_preview(const std::shared_ptr<retas::Document>&,QRect,bool check) const;
    PreviewCandidate prepare_preview_data(const std::shared_ptr<retas::Document>&,const retas::DocumentData&,std::shared_ptr<const retas::FloatingSelection>,QRect,bool check,const retas::DrawingPreviewMask* temporary=nullptr) const;
    void prepare_preview_write(PreviewCandidate&) const;
    void publish_preview(PreviewCandidate&&,bool full);
    QImage compose_native_preview(QRect,const std::vector<LightTableRenderItem>&,bool display);
    retas::PreviewImage prepare_light_table(QRect,const std::vector<LightTableRenderItem>&);
    retas::LightTableScene prepare_light_table_scene(const std::vector<LightTableRenderItem>&) const;
    std::vector<std::pair<QPoint,QImage>> light_table_images(QRect,const std::vector<LightTableRenderItem>&);
    std::optional<retas::LightTableScene> light_table_scene_;
    QPointF pan_;
    double zoom_{1};
    ZoomOptions zoom_options_;
    std::optional<QRectF> zoom_preview_;
    bool initial_fit_{true};
    QRect gesture_damage_;
    bool raster_gesture_changed_{};
    QPoint fill_plane_origin_;
    QSize fill_target_size_;
    double fill_resolution_{144};
    bool fill_use_mm_{};
    int fill_layer_index_{-1};
    int fill_plane_index_{-1};
    std::uint64_t fill_generation_{};
    std::uint64_t fill_session_serial_{};
    std::optional<retas::RasterSelection> fill_selection_;
    retas::RegionSelection fill_region_selection_;
    std::uint64_t fill_selection_generation_{};
    retas::SpreadFillSettings spread_fill_session_;
    retas::Pixel spread_fill_sample_;
    std::optional<int> spread_fill_face_;
    QTimer* spread_fill_timer_{};
    QTimer* stylos_mouse_poll_{};
    QTimer* pen_undo_timer_{};
    std::shared_ptr<retas::StylosPenHistoryGroup> pen_history_;
    void begin_pen_history();
    void refresh_region(QRect region);
    void paint_measure(QPainter& painter);
    QImage light_table_image(QRect,const std::vector<LightTableRenderItem>&,bool display=true);
    bool fill_target_matches() const;
    QPointF fill_local_point(QPointF document_point) const;
    int spread_fill_width() const;
    bool apply_spread_fill_segment(QPointF from,QPointF to);
    void finish_spread_fill(QPointF point);
    void flush_spread_fill(std::uint64_t* settled_generation=nullptr);
    void cancel_gesture_impl(std::uint64_t* settled_generation);
    void reset_fill_session();
    bool paint_at(QPointF from,QPointF to,qreal pressure);
    QPointF document_point(QPointF point) const;
    retas::SnapSettings snap_settings_;
    struct GestureSnap {bool configured{};std::string tool;};
    GestureSnap gesture_snap_;
    std::optional<QPointF> snap_client_point(QPointF raw) const;
    QPointF begin_snap(QPointF raw);
    QPointF gesture_snap_point(QPointF raw,Qt::KeyboardModifiers) const;
    void set_zoom_at(double value,QPointF document_anchor,QPointF viewport_anchor);
    void step_zoom_at(bool zoom_in,QPointF viewport_anchor);
    void set_native_zoom_at(double,QPointF viewport_anchor);
    void step_native_zoom_at(bool,QPointF viewport_anchor);
    std::optional<retas::NativeViewport> clamped_native_viewport_projection() const;
    struct ExtendedGesture;
    std::shared_ptr<ExtendedGesture> extended_gesture_;
    bool begin_extended(QPointF,qreal,Qt::KeyboardModifiers);
    enum class StrokeDispatch { Event, Retained, Drain };
    void move_extended(QPointF,qreal,Qt::KeyboardModifiers,StrokeDispatch=StrokeDispatch::Event);
    void poll_stylos_pointer(bool draining=false);
    void schedule_stylos_mouse_poll();
    void drain_stylos_tablet_release(QPointF,qreal,Qt::KeyboardModifiers);
    void finish_extended(QPointF,qreal,Qt::KeyboardModifiers);
    bool key_extended(int);
    bool extended_pointer_down() const;
    void cancel_extended(bool restore=true);
    void paint_extended(QPainter&);
    void paint_preference_frames(QPainter&);
    void publish_extended(retas::Rect,bool,const std::string&,PreviewCandidate* = nullptr);
    void begin(QPointF point,qreal pressure,Qt::MouseButton button,Qt::KeyboardModifiers modifiers);
    void move(QPointF point,qreal pressure,Qt::KeyboardModifiers modifiers);
    void finish(QPointF point,qreal pressure,Qt::KeyboardModifiers modifiers);
protected:
    bool event(QEvent*) override;
    bool eventFilter(QObject*,QEvent*) override;
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void tabletEvent(QTabletEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void keyReleaseEvent(QKeyEvent*) override;
public:
    struct PreparedDocumentView {
        std::shared_ptr<retas::Document> document;
        QImage display, color_check;
        QImage preview_layers,color_check_source;
        std::optional<retas::PreviewScene> preview_scene;
        std::shared_ptr<const retas::FloatingPreview> floating_preview;
        std::shared_ptr<const retas::FloatingSelection> floating_key;
        QPointF pan;
        double zoom{};
        std::uint64_t pixels{};
    };
    PreparedDocumentView prepare_document_view(std::shared_ptr<retas::Document>, QPointF center) const;
    void commit_document_view(PreparedDocumentView&&) noexcept;
    void end_pen_history_group();
    bool document_handoff_ready() const {return !modal_tool_overlay&&!extended_gesture_&&!text_session_&&!text_modal_&&!light_move_session_&&!rect_session_&&!trace_session_&&!wand_nudge_session_&&!raster_stroke_session_&&!before_&&!drawing_&&!panning_&&!zooming_&&!spread_fill_pending_&&!fill_document_&&!lasso_session_&&!filter_tool_session_&&!spuit_session_&&!layer_move_session_&&!guide_create_session_&&!guide_edit_session_;}
    // Settle this view, admitting its own pending SPFL commit but rejecting
    // document edits or fresh gestures started by synchronous notifications.
    bool settle_for_edit();
    bool guide_edit_active() const {return guide_edit_session_.has_value();}
    bool stylos_modal_drag_active() const;
    bool route_stylos_contour_key(QKeyEvent*);
    std::shared_ptr<retas::Document> gesture_document() const;
    std::uint64_t rendered_pixels{};
    std::shared_ptr<retas::Document> document;
    std::string tool{"PNCL"};
    retas::PaintOptions options;
    retas::LinePushSettings line_push_settings;
    retas::LineToolSettings line_tool_settings;
    retas::ShapeToolSettings shape_tool_settings;
    retas::PolylineToolSettings polyline_tool_settings;
    retas::GradationToolSettings gradation_tool_settings;
    retas::StampToolSettings stamp_tool_settings;
    std::shared_ptr<retas::StampTool> stamp_tool{std::make_shared<retas::StampTool>()};
    std::shared_ptr<std::weak_ptr<retas::Document>> stamp_source{std::make_shared<std::weak_ptr<retas::Document>>()};
    retas::BrushToolSettings brush_tool_settings;
    retas::AirbrushToolSettings airbrush_tool_settings;
    retas::EraserSettings eraser_tool_settings;
    // Document-shared committed bounds. Until nonrectangular consumers are
    // wired, this UI adapter exposes only the core selection's bounds.
    std::optional<retas::Rect> selection() const;
    // Low-level runtime assignment, without a history item; UI selection
    // commands use Document::select_region after settling document views.
    void set_selection(const std::optional<retas::Rect>&);
    int tolerance{};
    retas::FillSettings fill_settings;
    void set_fill_settings(retas::FillSettings settings);
    void edit_current_text_settings();
    retas::SpuitSettings spuit_settings;
    retas::LayerMoveSettings layer_move_settings;
    std::shared_ptr<retas::LayerMovePhase> layer_move_phase{std::make_shared<retas::LayerMovePhase>()};
    void set_layer_move_settings(retas::LayerMoveSettings);
    void set_grid_visible(bool visible);
    void set_guide_visible(bool visible);
    retas::SnapSettings snap_settings() const {return snap_settings_;}
    void set_snap_settings(retas::SnapSettings value) {snap_settings_=value;}
    static std::uint64_t guide_color();
    static void set_guide_color(std::uint64_t color);
    void set_measure_visible(bool visible);
    bool measure_visible() const {return measure_visible_;}
    QRect drawable_rect() const;
    QPointF drawable_center() const;
    std::uint64_t grid_visibility_revision() const {return grid_visibility_revision_;}
    bool use_alpha{};
    bool lasso_pointer_down() const {return lasso_session_&&lasso_session_->pointer_down;}
    retas::SelectRectSettings select_rect_settings;
    void set_selection_view_orientation(int degrees,bool mirror_x=false,bool mirror_y=false);
    std::array<int,3> selection_view_orientation() const {return {selection_view_degrees_,selection_view_mirror_x_,selection_view_mirror_y_};}
    retas::SelectWandSettings select_wand_settings;
    retas::SelectTraceSettings select_trace_settings;
    bool select_wand_metric{};
    retas::SelectLassoSettings select_lasso_settings;
    void set_select_lasso_settings(retas::SelectLassoSettings settings) {select_lasso_settings=settings;}
    retas::LineColorSettings line_color_settings;
    void set_line_color_settings(retas::LineColorSettings settings);
    retas::LineSmoothToolSettings line_smooth_settings;
    void set_line_smooth_settings(retas::LineSmoothToolSettings);
    retas::JointLineSettings joint_line_settings;
    void set_joint_line_settings(retas::JointLineSettings);
    retas::LineVolumeSettings line_volume_settings;
    void set_line_volume_settings(retas::LineVolumeSettings);
    retas::FilterToolSettings blur_tool_settings{retas::default_filter_tool_settings(retas::FilterToolKind::Blur)};
    retas::FilterToolSettings dust_tool_settings{retas::default_filter_tool_settings(retas::FilterToolKind::Dust)};
    void set_filter_tool_settings(retas::FilterToolKind kind,retas::FilterToolSettings settings);
    std::shared_ptr<retas::PressureSetting> pressure_setting{std::make_shared<retas::PressureSetting>()};
    std::function<void(QPoint)> context_menu_requested;
    void refresh_preference_cursor(bool drawing=false);
    bool pressure_enabled{true},grid_visible{},guide_visible{true};
    std::shared_ptr<LightTableModel> light_table_model;
    bool light_move_show_guideline{true};
    int text_operation{};
    bool text_attach_line{};
    std::function<void()> changed;
    std::function<void(QRect)> pixels_changed;
    std::function<retas::FillReferences()> fill_references;
    std::function<std::optional<retas::Pixel>(QPointF)> light_table_color_at;
    std::function<std::vector<LightTableRenderItem>()> light_table_render_items;
    std::function<void(retas::Pixel)> color_picked;
    std::function<void(retas::Point,std::uint64_t)> consecutive_fill_point;
    QPointF tool_document_point(QPointF point) const {return document_point(point);}
    bool native_tool_view_supported() const {return native_viewport_projection().has_value();}
    std::function<void(QPainter&)> modal_tool_overlay;
    std::function<void()> geometry_tool_requested;
    std::function<void(double)> pressure_changed;
    std::function<void(QString)> error;
    explicit Canvas(std::shared_ptr<retas::Document> doc,QWidget* parent=nullptr);
    ~Canvas() override;
    void refresh();
    void refresh_damage(QRect region) {refresh_region(region);}
    void fit();
    void initialize_preference_view();
    void set_zoom(double value);
    double zoom() const {return zoom_;}
    void set_zoom_options(ZoomOptions value) {zoom_options_=value;}
    ZoomOptions zoom_options() const {return zoom_options_;}
    void step_zoom(bool zoom_in);
    QTransform document_to_viewport() const;
    QPointF pan() const {return pan_;}
    void set_view_transform(double zoom,QPointF pan);
    QPointF map_to_document(QPointF point) const {return document_point(point);}
    const std::optional<QRectF>& zoom_preview_rect() const {return zoom_preview_;}
    void set_color_check(bool enabled);
    bool color_check() const {return color_check_;}
    std::shared_ptr<const retas::Raster> motion_light_table();
    bool transparent_view{};
    void set_transparent_view(bool value){if(transparent_view!=value){transparent_view=value;refresh();}}
    void set_paint_check_rgb(bool enabled);
    bool paint_check_rgb() const {return paint_check_rgb_;}
    // Document-only cache, excluding view-local LightTable. Native previews
    // retain complement RGB and alpha; paintEvent resolves display separately.
    // File export continues to use the document's format-specific renderer.
    void validate_floating_preview(const retas::DocumentData&,std::shared_ptr<const retas::FloatingSelection>) const;
    const QImage& display_cache() const {return cached_;}
    const QImage& view_cache() const {return color_check_?color_check_cached_:cached_;}
    void cancel_gesture();
};
}
