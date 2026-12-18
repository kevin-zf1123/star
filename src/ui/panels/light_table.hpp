#pragma once

#include "retas/document.hpp"
#include "retas/fill.hpp"
#include <QColor>
#include <QByteArray>
#include <QPointF>
#include <QPolygonF>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QTransform>
#include <QWidget>
#include <compare>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

class QDragEnterEvent;
class QDropEvent;
class QSettings;

namespace paintman {

enum class LightTableDisplayMode : std::uint8_t { Color, Monotone, Halftone };

enum class LightTableViewLayer : std::uint32_t {
    Draw = 0x001,
    Paint = 0x002,
    Draft = 0x004,
    Shadow = 0x008,
    CameraFrame = 0x010,
    Modify = 0x020,
    RasterNormal = 0x040,
    Text = 0x080,
    Indicate = 0x100,
    VanishingPoint = 0x200,
    AllKnown = 0x3ff,
};

struct LightTableViewLayerState {
    std::uint64_t id{};
    std::uint32_t mask{};
};

struct LightTableTransform {
    QPointF offset;
    int scale_percent{100};
    int angle_degrees{};
    bool mirror_horizontal{};
    bool mirror_vertical{};
    // Preserve the native RCLength object (including padding) until edited.
    std::array<QByteArray,2> native_offset;
    QPointF native_offset_display;
    double offset_dpi{};
    QPointF offset_at(double dpi) const;
    LightTableTransform at_dpi(double dpi) const;
    bool operator==(const LightTableTransform&) const = default;
};

// Decoder provenance is explicit: bitmap resources do not imply native centers.
struct LightTableGeometry {
    QSize size;
    double dpi{144};
    std::optional<std::array<retas::Length,2>> center;
    static LightTableGeometry from_document(const retas::DocumentData&, bool native_center);
    QPointF center_at(double target_dpi) const;
    QPointF continuous_center_at(double target_dpi) const;
};

struct LightTableEntry {
    std::uint64_t id{};
    QString path;
    QString path_3d;
    QString file_time;
    std::shared_ptr<const retas::DocumentData> source_document;
    std::shared_ptr<const retas::Raster> composite_raster;
    std::shared_ptr<const retas::Raster> line_raster;
    std::shared_ptr<const retas::Raster> paint_raster;
    std::shared_ptr<const retas::Raster> only_line_raster;
    std::shared_ptr<const retas::Raster> only_paint_raster;
    std::shared_ptr<const retas::Raster> display_composite_raster;
    std::shared_ptr<const retas::Raster> display_line_raster;
    std::shared_ptr<const retas::Raster> display_paint_raster;
    QStringList sibling_paths;
    int sibling_index{-1};
    bool sequence_source{};
    bool selected{};
    bool visible{true};
    int opacity{90};
    double resolution{144.0};
    LightTableGeometry geometry;
    LightTableTransform transform;
    QColor monotone_color{Qt::black};
    std::uint32_t monotone_color_wire{};
    std::uint32_t flags{};
    std::uint32_t view_layers{static_cast<std::uint32_t>(LightTableViewLayer::AllKnown)};
    std::int32_t info_3d{};
};

struct LightTableSet {
    QString name;
    std::vector<std::shared_ptr<LightTableEntry>> entries;
    int all_opacity{100};
    QPointF center;
    std::array<QByteArray,2> native_center;
    QPointF native_center_display;
    double center_dpi{};
    QPointF center_at(double dpi) const;
    bool only_line{};
    bool only_paint{};
    QString recent_directory;
};

struct LightTablePolicy {
    int sequence{1};
    bool clear_current_table{};
    bool high_quality_rotation{};
    bool auto_opacity{};
    int opacity_max{90};
    int opacity_down{10};
    bool see_through{};
    bool put_original_image{};
    bool sync_3d{};
    int step_3d{1};
    auto operator<=>(const LightTablePolicy&) const = default;
};

struct LightTableLoadFailure {
    QString path;
    QString message;
};

struct LightTableLoadResult {
    int loaded{};
    int removed{};
    std::vector<LightTableLoadFailure> failures;
    bool changed() const { return loaded != 0 || removed != 0; }
};

struct LightTableRenderItem {
    std::uint64_t id{};
    // The raster already contains the selected Color/Monotone/Halftone
    // channel transform. The consumer only applies geometry and composition.
    std::shared_ptr<const retas::Raster> raster;
    QTransform reference_to_document;
    QTransform document_to_reference;
    double opacity{1.0};
    int effective_opacity_percent{100};
    bool see_through{};
    LightTableDisplayMode display_mode{LightTableDisplayMode::Color};
    QColor monotone_color{Qt::black};
    // Native row composition applies the color mapping itself. Keep the
    // existing mapped raster for older consumers and direct reference tools.
    std::shared_ptr<const retas::Raster> unmapped_raster;
};

struct LightTableSequenceContext {
    QStringList paths;
    int current_index{};
    int radius{1};
};

class LightTableModel final {
public:
    LightTableModel();

    const std::vector<LightTableSet>& sets() const { return sets_; }
    int current_set_index() const { return current_set_; }
    const LightTableSet* current_set() const;
    const LightTableEntry* entry(std::uint64_t id) const;
    std::vector<const LightTableEntry*> selected_entries() const;
    LightTablePolicy policy() const { return policy_; }
    std::uint64_t revision() const { return revision_; }

    class PreparedSwap {
        friend class LightTableModel;
        std::vector<std::shared_ptr<LightTableEntry>> entries_;
        const LightTableModel* owner_{};
        std::shared_ptr<const int> owner_token_;
        std::uint64_t revision_{};
        int set_{};
        QPointF viewport_center_;
    public:
        PreparedSwap() = default;
        PreparedSwap(PreparedSwap&&) noexcept = default;
        PreparedSwap& operator=(PreparedSwap&&) noexcept = default;
        PreparedSwap(const PreparedSwap&) = delete;
        QPointF viewport_center() const { return viewport_center_; }
    };
    PreparedSwap prepare_swap(std::uint64_t selected_id, const QString& former_path,
                              const LightTableGeometry& old_document,
                              double new_document_dpi, QPointF old_viewport_center) const;
    bool can_commit(const PreparedSwap&) const noexcept;
    void commit_swap(PreparedSwap&&) noexcept;
    void publish_swap();

    bool set_current_set(int index);
    int add_set(const QString& name);
    bool rename_current_set(const QString& name);
    bool remove_current_set();
    void set_policy(LightTablePolicy policy);

    LightTableLoadResult load_paths(const QStringList& paths, bool sequence_source = false);
    LightTableLoadResult reload_selected();
    LightTableLoadResult register_sequence(const LightTableSequenceContext& sequence);
    bool remove_selected();
    bool remove_all();
    bool replace_selected_source(const QString& path);
    bool navigate_selected(int direction);
    bool goto_selected_frame(int zero_based_index);

    bool select_only(std::uint64_t id);
    bool set_selected(std::span<const std::uint64_t> ids);
    bool set_entry_visible(std::uint64_t id, bool visible);
    bool set_entry_opacity(std::uint64_t id, int opacity);
    // One captured LTMV population publishes before its single notification.
    bool apply_tool_transforms(std::uint64_t expected_revision,
        const std::vector<std::pair<std::uint64_t,LightTableTransform>>& transforms,
        std::optional<QPointF> center = {},bool notify=true,double coordinates_dpi=0);
    void publish_alignment();
    bool set_entry_transform(std::uint64_t id, LightTableTransform transform);
    bool set_entry_offsets(std::uint64_t id,const LightTableTransform&);
    bool set_entry_display_mode(std::uint64_t id, LightTableDisplayMode mode);
    bool set_selected_display_mode(LightTableDisplayMode mode);
    bool set_entry_monotone_color(std::uint64_t id, QColor color);
    bool set_selected_monotone_color(QColor color);
    bool set_entry_view_layers(std::uint64_t id, std::uint32_t mask);
    bool set_entries_view_layers(std::span<const LightTableViewLayerState> states);
    bool set_all_opacity(int opacity);
    bool set_center(QPointF center);
    bool set_only_line(bool enabled);
    bool set_only_paint(bool enabled);
    bool reset_selected_alignment();
    bool toggle_show_all();
    bool toggle_hide_all();

    std::vector<std::pair<std::uint64_t,QPolygonF>> alignment_quads(const LightTableGeometry&) const;
    std::vector<LightTableRenderItem> render_items(QSize document_size,
                                                    double document_dpi = 144.0) const;
    std::vector<LightTableRenderItem> render_items(const LightTableGeometry&) const;
    // Returned raster pointers are borrowed from this model and remain valid
    // for a synchronous fill call while the owning shared model is retained.
    retas::FillReferences fill_references(QPointF active_plane_origin,
                                          QSize document_size,
                                          double document_dpi = 144.0) const;
    retas::FillReferences fill_references(QPointF, const LightTableGeometry&) const;
    std::optional<retas::Pixel> color_at(QPointF document_point,
                                         QSize document_size,
                                         double document_dpi = 144.0) const;
    std::optional<retas::Pixel> color_at(QPointF, const LightTableGeometry&) const;
    bool has_light_line() const;
    bool has_light_color() const;

    LightTableLoadResult restore_settings(QSettings& settings,
                                          const QString& root = "Data/LightTable");
    void store_transfer(QSettings&) const;
    LightTableLoadResult load_transfer(QSettings&);
    void save_settings(QSettings& settings,
                       const QString& root = "Data/LightTable") const;

    std::function<void()> changed;
    std::function<void(const QString&)> error;

private:
    enum class VisibilitySnapshot { None, ShowAll, HideAll };
    std::vector<LightTableSet> sets_;
    int current_set_{};
    LightTablePolicy policy_;
    std::uint64_t next_id_{1};
    std::shared_ptr<const int> owner_token_{std::make_shared<const int>(0)};
    std::uint64_t revision_{};
    VisibilitySnapshot visibility_snapshot_mode_{VisibilitySnapshot::None};
    std::vector<bool> visibility_snapshot_;

    std::shared_ptr<LightTableEntry> materialize(const QString& path, bool sequence_source) const;
    bool replace_entry_source(LightTableEntry& entry, const QString& path) const;
    void apply_auto_opacity(LightTableSet& set) const;
    void clear_visibility_snapshot();
    void notify_changed();
};

enum class LightTableCommandState : std::uint8_t { Disabled, Enabled, Checked };

class LightTablePanel final : public QWidget {
public:
    explicit LightTablePanel(QWidget* parent = nullptr);
    ~LightTablePanel() override;

    void set_model(std::shared_ptr<LightTableModel> model);
    std::shared_ptr<LightTableModel> model() const;
    void set_interaction_blocked(bool blocked);
    bool interaction_blocked() const;
    void refresh();
    LightTableCommandState command_state(const QString& public_command) const;
    bool execute_command(const QString& public_command);

    std::function<double()> target_dpi;
    std::function<std::optional<retas::BaseInfo>()> target_base;
    std::function<void(const QString&)> open_copy_requested;
    // The owner prepares and commits both the model and the same Canvas.
    std::function<bool(const QString&)> swap_image_requested;
    std::function<std::optional<LightTableSequenceContext>()> sequence_context_requested;
    std::function<void(int direction)> linked_sequence_step_requested;
    std::function<void()> linked_sequence_goto_requested;
    std::function<void()> model_changed;
    std::function<void(const QString&)> error;

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace paintman
