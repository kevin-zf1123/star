#pragma once
#include "retas/filter_tool_settings.hpp"
#include "retas/document.hpp"
#include <QWidget>
#include <functional>
class QComboBox;
class QDoubleSpinBox;
class QSpinBox;
class QCheckBox;
class QLabel;
namespace paintman {
class FilterToolOptions final : public QWidget {
    retas::FilterToolKind kind_;
    retas::FilterToolSettings settings_;
    bool use_mm_{};
    QComboBox *mode_{}, *units_{}, *dust_type_{};
    QDoubleSpinBox *range_mm_{}, *size_mm_{};
    QSpinBox *range_px_{}, *size_px_{};
    QCheckBox *pressure_{}, *sync_{};
    QLabel* note_{};
    void refresh_controls();
    void persist() const;
    void publish();
public:
    explicit FilterToolOptions(retas::FilterToolKind kind, QWidget* parent = nullptr);
    retas::FilterToolSettings settings() const { return settings_; }
    void set_settings(retas::FilterToolSettings settings);
    void set_use_mm(bool enabled);
    int option_state(std::uint32_t public_id) const;
    retas::CommandOutcome execute_option(std::uint32_t public_id);
    std::function<void()> changed;
    std::function<void(bool)> units_changed;
};
} // namespace paintman
