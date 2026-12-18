#pragma once
#include "retas/document.hpp"
#include "retas/selection_wand.hpp"
#include <QWidget>
#include <functional>
class QComboBox;
class QCheckBox;
class QDoubleSpinBox;
class QSpinBox;
namespace paintman {
class SelectWandOptions final : public QWidget {
    retas::SelectWandSettings settings_;
    bool metric_{};
    QComboBox* combine_{};
    QCheckBox *move_image_{},*close_gap_{};
    QDoubleSpinBox* gap_{};
    QSpinBox* margin_{};
    void refresh_controls();
    void persist() const;
    void publish();
public:
    explicit SelectWandOptions(QWidget* parent=nullptr);
    retas::SelectWandSettings settings() const {return settings_;}
    void set_settings(retas::SelectWandSettings);
    void set_metric(bool);
    int option_state(std::uint32_t public_id) const;
    retas::CommandOutcome execute_option(std::uint32_t public_id);
    std::function<void()> changed;
};
}
