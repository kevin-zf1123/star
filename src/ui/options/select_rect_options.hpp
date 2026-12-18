#pragma once
#include "retas/document.hpp"
#include "retas/selection_tools.hpp"
#include <QWidget>
#include <functional>
class QComboBox;class QCheckBox;class QDoubleSpinBox;
namespace paintman {
class SelectRectOptions final : public QWidget {
    retas::SelectRectSettings settings_;
    QComboBox *shape_{},*combine_{},*validation_{};
    QCheckBox *move_{},*ratio_{},*center_{},*rotate_{},*angle_{};
    QDoubleSpinBox *width_{},*height_{};
    void refresh();void persist() const;void publish();
public:
    explicit SelectRectOptions(QWidget* parent=nullptr);
    retas::SelectRectSettings settings() const {return settings_;}
    void set_settings(retas::SelectRectSettings);
    int option_state(std::uint32_t) const;
    retas::CommandOutcome execute_option(std::uint32_t);
    std::function<void()> changed;
};
}
