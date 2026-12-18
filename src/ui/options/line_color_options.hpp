#pragma once
#include "retas/line_color.hpp"
#include <QWidget>
#include <functional>
class QComboBox;
class QDoubleSpinBox;
class QSpinBox;
class QCheckBox;
class QLabel;
namespace paintman {
class LineColorOptions final : public QWidget {
    retas::LineColorSettings settings_;
    bool use_mm_{};
    QComboBox *mode_{},*units_{};
    QDoubleSpinBox* millimeters_{};
    QSpinBox* pixels_{};
    QCheckBox *pressure_{},*sync_{},*whole_vector_{};
    QLabel* note_{};
    void refresh_controls();
    void persist() const;
    void publish();
public:
    explicit LineColorOptions(QWidget* parent=nullptr);
    retas::LineColorSettings settings()const{return settings_;}
    void set_settings(retas::LineColorSettings settings);
    void set_use_mm(bool enabled);
    int option_state(std::uint32_t public_id)const;
    retas::CommandOutcome execute_option(std::uint32_t public_id);
    std::function<void()> changed;
    std::function<void(bool)> units_changed;
};
}
