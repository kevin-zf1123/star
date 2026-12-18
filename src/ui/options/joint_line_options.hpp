#pragma once
#include "retas/joint_line.hpp"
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
class JointLineOptions final : public QWidget {
    retas::JointLineSettings settings_;
    bool use_mm_{},stylos_active_{};
    retas::StylosInputPlatform platform_{width_field_platform};
    bool bind_fields();
    QComboBox *range_{},*units_{};
    std::array<QSpinBox*,4> pixels_{};
    std::array<StylosWidthField*,4> millimeters_{};
    QCheckBox *pressure_{},*sync_{};
    QCheckBox *gather_{},*smooth_width_{},*smooth_line_{};
    QLabel* note_{};
    void refresh_controls();
    void persist() const;
    void publish();
public:
    explicit JointLineOptions(QWidget* parent=nullptr);
    retas::JointLineSettings settings() const {return settings_;}
    void set_settings(retas::JointLineSettings);
    void set_use_mm(bool);
    bool set_stylos_active(bool,retas::StylosInputPlatform=width_field_platform);
    int option_state(std::uint32_t public_id) const;
    retas::CommandOutcome execute_option(std::uint32_t public_id);
    std::function<void()> changed;
    std::function<void(bool)> units_changed;
};
}
