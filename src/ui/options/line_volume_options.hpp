#pragma once
#include "retas/line_volume.hpp"
#include "stylos_width_field.hpp"
#include <QWidget>
#include <array>
#include <functional>
class QComboBox;
class QDoubleSpinBox;
class QSpinBox;
class QCheckBox;
class QLabel;
namespace paintman {
class LineVolumeOptions final : public QWidget {
    retas::LineVolumeSettings settings_;
    bool use_mm_{},stylos_active_{};
    retas::StylosInputPlatform platform_{width_field_platform};
    bool bind_fields();
    QComboBox *range_{},*units_{},*type_{};
    QSpinBox* width_px_{};
    StylosWidthField* width_mm_{};
    std::array<QSpinBox*,3> amount_px_{};
    std::array<StylosWidthField*,3> amount_mm_{};
    StylosWidthField *mult_{},*div_{};
    QCheckBox *pressure_{},*sync_{},*whole_{};
    QLabel* note_{};
    void refresh_controls();
    void persist() const;
    void publish();
public:
    explicit LineVolumeOptions(QWidget* parent=nullptr);
    retas::LineVolumeSettings settings() const {return settings_;}
    void set_settings(retas::LineVolumeSettings);
    void set_use_mm(bool);
    bool set_stylos_active(bool,retas::StylosInputPlatform=width_field_platform);
    int option_state(std::uint32_t public_id) const;
    retas::CommandOutcome execute_option(std::uint32_t public_id);
    std::function<void()> changed;
    std::function<void(bool)> units_changed;
};
}
