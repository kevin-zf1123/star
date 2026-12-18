#pragma once

#include "retas/raster_stroke.hpp"
#include <QWidget>
#include <functional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QSpinBox;

namespace paintman {

class RasterStrokeOptions final : public QWidget {
    retas::BrushToolSettings brush_;
    retas::AirbrushToolSettings airbrush_;
    QString active_tool_{"BRSH"};
    bool use_mm_{};
    QFormLayout* common_form_{};
    QWidget* brush_group_{};
    QWidget* airbrush_group_{};
    QComboBox* units_{};
    QDoubleSpinBox* width_mm_{};
    QSpinBox* width_px_{};
    QCheckBox* pressure_{};
    QCheckBox* sampling_{};
    QSpinBox* sampling_level_{};
    QComboBox* pattern_{};
    QCheckBox* mask_{};
    QSpinBox* hardness_{};
    QSpinBox* interval_{};
    QCheckBox* fade_{};
    QSpinBox* fade_step_{};
    QCheckBox* opacity_pressure_{};
    QCheckBox* repeat_{};
    retas::RasterStrokeSettings& active_settings();
    void load(const QString& tool);
    void persist(const QString& tool) const;
    void refresh_controls();
    void notify_changed();
public:
    enum class OptionState { Enabled=1,Disabled=2 };
    struct OptionResult {int legacy_result{};bool changed{};};
    explicit RasterStrokeOptions(QWidget* parent=nullptr);
    ~RasterStrokeOptions() override;
    void save_preferences() const {persist(active_tool_);}
    retas::BrushToolSettings brush_settings() const{return brush_;}
    retas::AirbrushToolSettings airbrush_settings() const{return airbrush_;}
    retas::RasterStrokeSettings settings() const;
    void set_brush_settings(const retas::BrushToolSettings&);
    void set_airbrush_settings(const retas::AirbrushToolSettings&);
    void set_active_tool(const QString&);
    QString active_tool() const{return active_tool_;}
    void set_use_mm(bool);
    bool use_mm() const{return use_mm_;}
    // Public IDs only. Native supported-query returns 1 even for true toggles.
    OptionState option_state(std::uint32_t public_id) const;
    OptionResult execute_option(std::uint32_t public_id);
    OptionResult repeat_tool_shortcut();
    std::function<void()> changed;
};

} // namespace paintman
