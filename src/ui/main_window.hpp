#pragma once
#include "canvas/canvas.hpp"
#include "native_owner_close_queue.hpp"
#include "io/document_io.hpp"
#include "retas/profiles.hpp"
#include "io/file_workflow.hpp"
#include "retas/pressure_setting.hpp"
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <vector>
#include <QMainWindow>
#include <QDockWidget>
#include <QMap>
#include <QMdiArea>
#include <QPointer>
#include <QMdiSubWindow>
#include <QTreeWidget>
#include <QDoubleSpinBox>
#include <QPushButton>
#include <QCheckBox>
#include <QLabel>

class QMenu;
class QTabBar;
class QToolBar;
class QToolButton;
class QRubberBand;
namespace retas {class ColorChartDocument;class ScoreDocument;}

namespace paintman {
class NativeLayerPalette;
class ColorLocator;
class ExtendedToolOptions;
class PrintWorkflow;
class ColorReplaceDialog;
class ColorReplaceSourceDialog;
class ColorPalette;
class ReferencePanel;
class SequencePanel;
class BatchPalette;
class FillOptions;
class SelectRectOptions;
class SelectLassoOptions;
class SelectWandOptions;
class SelectTraceOptions;
class RasterStrokeOptions;
class EraserOptions;
class LineColorOptions;
class LineVolumeOptions;
class JointLineOptions;
class FilterToolOptions;
class GeometryToolOptions;
class SpuitOptions;
class LayerMoveOptions;
class GridSettingsDialog;
class SidebarWorkspace;
class ColorChartEditor;
class ScoreEditor;
class PlaneSplitDialog;
class LightTableModel;
class LightTablePanel;
class StartPage;
struct FilterState;
class MainWindow : public QMainWindow {
    QPointer<ColorReplaceDialog> color_replace_;
    QMdiArea* workspace_{};
    QTreeWidget* layers_{};
    NativeLayerPalette* layer_palette_{};
    ColorPalette* palette_{};
    ReferencePanel* reference_{};
    ColorLocator* locator_{};
    SequencePanel* sequence_{};
    BatchPalette* batch_palette_{};
    FillOptions* fill_options_{};
    QPointer<GeometryToolOptions> geometry_options_;
    QPointer<SelectRectOptions> select_rect_options_;
    QPointer<SelectLassoOptions> select_lasso_options_;
    QPointer<SelectWandOptions> select_wand_options_;
    QPointer<SelectTraceOptions> select_trace_options_;
    ExtendedToolOptions* extended_tool_options_{};
    std::shared_ptr<retas::StampTool> stamp_tool_{std::make_shared<retas::StampTool>()};
    std::shared_ptr<std::weak_ptr<retas::Document>> stamp_source_{std::make_shared<std::weak_ptr<retas::Document>>()};
    QPointer<RasterStrokeOptions> raster_stroke_options_;
    QPointer<EraserOptions> eraser_options_;
    std::uint64_t select_lasso_provider_serial_{};
    LineColorOptions* line_color_options_{};
    QPointer<LineVolumeOptions> line_volume_options_;
    QPointer<JointLineOptions> joint_line_options_;
    FilterToolOptions *blur_tool_options_{},*dust_tool_options_{};
    SpuitOptions* spuit_options_{};
    QPointer<LayerMoveOptions> layer_move_options_;
    QPointer<GridSettingsDialog> grid_settings_dialog_;
    void edit_grid_settings();
    void edit_layer_properties(bool name_only);
    void edit_plane_properties();
    void edit_layer_plane(const QString& command);
    void edit_image_size();
    void edit_image_resolution();
    void edit_plane_settings();
    void edit_geometry_tool(bool vanishing);
    std::shared_ptr<retas::LayerMovePhase> layer_move_phase_{std::make_shared<retas::LayerMovePhase>()};
    std::uint64_t layer_move_provider_serial_{};
    std::array<std::uint64_t,5> filter_provider_serial_{};
    std::uint64_t fill_provider_serial_{};
    std::uint64_t tool_selection_serial_{};
    std::uint64_t layer_selection_serial_{};
    ColorReplaceSourceDialog* replace_source_{};
    QPointer<PlaneSplitDialog> plane_split_;
    LightTablePanel* light_table_{};
    std::unique_ptr<FilterState> filter_state_;
    std::array<ColorChartEditor*,5> chart_palettes_{};
    std::vector<QPointer<QMdiSubWindow>> views_;
    QPointer<QWidget> active_view_;
    QMap<retas::Document*,DocumentFileState> file_states_;
    QMap<Canvas*,std::shared_ptr<LightTableModel>> light_tables_;
    QMap<Canvas*,std::shared_ptr<retas::Document>> view_document_owners_;
    bool swapping_light_table_{};
    QMap<retas::Document*,std::uint64_t> rendered_generations_;
    bool synchronizing_{};
    bool closing_{};
    bool sequence_running_{};
    QPoint tab_drag_start_;
    QPointer<QTabBar> dragged_tab_bar_;
    QPointer<QMdiSubWindow> dragged_tab_host_;
    bool tab_drag_moved_{};
    QPointer<QMdiSubWindow> return_drag_host_;
    QPointer<QWidget> return_drag_view_;
    std::shared_ptr<retas::Document> return_drag_owner_;
    QPoint return_drag_start_;
    bool return_drag_moved_{};
    quint64 return_drag_serial_{};
    QRubberBand* document_drop_zone_{};
    bool reparenting_view_{};
    bool panels_locked_{};
    bool dock_tabs_pending_{};
    bool stacking_pending_{};
    bool restacking_{};
    bool maximizing_tab_{};
    SidebarWorkspace* sidebar_{};
    std::vector<QPointer<QMdiSubWindow>> detached_order_;
    QMap<QDockWidget*,QDockWidget::DockWidgetFeatures> dock_features_;
    QMap<QDockWidget*,Qt::DockWidgetAreas> dock_areas_;
    QByteArray layer_tree_signature_;
    int picked_palette_slot_{};
    QDoubleSpinBox* radius_{};
    QSpinBox* opacity_{};
    QCheckBox* pressure_{};
    QLabel* pressure_value_{};
    QPushButton* swatch_{};
    QMap<QString,QAction*> actions_;
    QMap<QString,QDockWidget*> docks_;
    retas::ShortcutProfile shortcuts_;
    retas::Pixel foreground_{0,0,0,65535};
    retas::Pixel alternate_{65535,65535,65535,65535};
    bool use_alpha_{};
    QString current_tool_{"SLRC"};
    int unnamed_{};
    RecentFiles recent_files_;
    QMenu* recent_files_menu_{};
    std::unique_ptr<PrintWorkflow> print_workflow_;
    void touch_recent_file(const QString& path);
    void refresh_recent_files();
    void edit_close_save_policy();
    void edit_preferences();
    void shadow_layer(bool settings);
    QPointer<QDialog> transform_dialog_;
    void transform_selection(retas::FloatingTransformCommand);
    void edit_pressure_setting();
    void apply_preferences();
    void show_motion_check(bool settings_only=false);
    std::shared_ptr<retas::PressureSetting> pressure_setting_{std::make_shared<retas::PressureSetting>()};
    bool confirm_close_chart(ColorChartEditor*);
    void new_score();
    void new_cut_folder();
    void edit_cut(const QString& command);
    void edit_score_frames(bool insert);
    void insert_score_layer();
    void export_swf();
    std::shared_ptr<NativeOwnerCloseQueue> native_owner_closes_{std::make_shared<NativeOwnerCloseQueue>()};
    void open_score(const QString&);
    void add_score(std::shared_ptr<retas::ScoreDocument>,const QString&);
    bool save_score(ScoreEditor*,bool save_as=false);
    bool confirm_close_score(ScoreEditor*);
    bool score_path_in_use(const QString&,const retas::ScoreDocument* except=nullptr) const;
    void refresh_score_views(const std::shared_ptr<retas::ScoreDocument>&,ScoreEditor* source=nullptr);
    bool settle_score_views(const std::shared_ptr<retas::ScoreDocument>&);
    StartPage* start_page_{};
    QToolButton* zoom_button_{};
    QToolButton* cel_button_{};
    QLabel* status_tool_{};
    QLabel* status_document_{};
    void build_toolbar(QToolBar* toolbar);
    void build_status_bar();
    void refresh_chrome();
    void refresh_tool_tips();
    QAction* action(const QString& id,const QString& text);
    void menus();
    void panels();
    bool publish_fill_settings();
    void update_context();
    void update_layer_tree(Canvas* canvas);
    void setup_sidebar();
    void show_panel(const QString& id);
    void ensure_tabbed_maximized(QMdiSubWindow* host);
    void schedule_dock_tabs();
    void configure_dock_tabs();
    void set_panels_locked(bool locked);
    void schedule_document_stacking();
    void cancel_tab_drag();
    void detach_view(QMdiSubWindow* host,std::optional<QPoint> drop_position={});
    void install_return_handle(QMdiSubWindow* host);
    void cancel_return_drag();
    bool document_drop_target(QPoint global) const;
    void queue_return_view(QMdiSubWindow* host);
    void return_view(QMdiSubWindow* host,QWidget* view,const std::shared_ptr<retas::Document>& owner);
    void add_document(std::shared_ptr<retas::Document> document,const QString& title,
                      std::optional<DocumentFileState> file={});
    Canvas* open_file_document(const QString& path);
    std::optional<LoadedDocument> prepare_file_document(const QString& path);
    bool swap_light_table_image(const QString& path);
    void new_document();
    void set_foreground(retas::Pixel color,bool force_refresh=false);
    void set_alternate(retas::Pixel color);
    void set_use_alpha(bool enabled);
    void persist_current_colors() const;
    std::vector<Canvas*> canvases() const;
    QMdiSubWindow* host_for(QWidget* view) const;
    QMdiSubWindow* add_view(QWidget* view,const QString& title);
    void activate_view(QWidget* view);
    void observe_view_activation(QWidget* view);
    void select_document_view(QMdiSubWindow* host);
    void bind_light_table(Canvas* canvas);
    void cancel_document_gestures(retas::Document* document);
    bool document_views_ready(const retas::Document* document) const noexcept;
    bool settle_document_views(const std::shared_ptr<retas::Document>& document);
    bool settle_document_content(const std::shared_ptr<retas::Document>& document);
    std::shared_ptr<retas::Document> settle_active_edit(Canvas* canvas);
    std::shared_ptr<retas::Document> settle_active_content(Canvas* canvas);
    ColorChartEditor* command_chart(const QString& command) const;
    void synchronize_document(Canvas* source);
    void refresh_document_views(retas::Document* document,Canvas* source=nullptr);
    void detach_active_view();
    bool confirm_close_view(QMdiSubWindow* host);
    bool save_chart(ColorChartEditor* editor,bool save_as=false,bool exact=false);
    void open_chart(const QString& path);
    void add_chart(std::shared_ptr<retas::ColorChartDocument> document,const QString& title);
    void apply_filter_command(const QString& command);
    void apply_line_edit_command(bool joint_line);
    void apply_airbrush_effect_command();
    void apply_close_fill_command();
    void open_sequence(const QString& directory);
    void open_sequence_document(const QString& path);
    struct SequenceChange { bool modified{}; bool cancelled{}; std::uint64_t pixels{}; };
    QString run_sequence(const QString& label, const std::function<SequenceChange(retas::DocumentData&,std::stop_token)>& transform,
                         retas::HistorySelection selection=retas::HistorySelection::RestoreSnapshot);
    void apply_sequence_color_replace();
    void apply_plane_split(bool all_sequence);
    bool save_all_documents(const QStringList& paths={});
    bool save_document(Canvas* canvas,bool save_as=false,bool exact=false);
    bool confirm_close(Canvas* canvas);
    void select_tool(const QString& tool,bool launch_editor=true);
    void execute(const QString& command);
    void apply_shortcuts();
    void show_color_replace();
    void apply_color_replace(bool all_documents);
    QPointer<Canvas> change_active(const QString& label,const std::function<void(retas::DocumentData&)>& operation,
                                  retas::HistorySelection selection=retas::HistorySelection::RestoreSnapshot);
    void error(const QString& message);
protected:
    bool eventFilter(QObject*,QEvent*) override;
    void closeEvent(QCloseEvent*) override;
    void showEvent(QShowEvent*) override;
    void dragEnterEvent(QDragEnterEvent*) override;
    void dropEvent(QDropEvent*) override;
public:
    explicit MainWindow();
    ~MainWindow() override;
    Canvas* active_canvas() const;
    ColorChartEditor* active_chart() const;
    ScoreEditor* active_score() const;
    void open_file(const QString& path);
};
}
