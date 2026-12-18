#pragma once

#include "retas/fill.hpp"

#include <QWidget>

#include <array>
#include <functional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QPushButton;
class QSpinBox;

namespace paintman {

class FillOptions final : public QWidget {
    retas::FillSettings settings_;
    QString active_tool_{"BKT "};
    QFormLayout* common_form_{};
    QWidget* include_colors_group_{};
    QWidget* bucket_group_{};
    QWidget* close_group_{};
    QWidget* spread_group_{};
    QComboBox* close_pen_type_{};
    QDoubleSpinBox* close_width_mm_{};
    QSpinBox* close_width_px_{};
    QCheckBox* close_pressure_{};
    QCheckBox* close_sync_{};
    QCheckBox* close_transparent_{};
    retas::Pixel foreground_{0, 0, 0, 65535};
    bool light_line_available_{};
    bool light_color_available_{};
    QComboBox* bank_{};
    QComboBox* units_{};
    QComboBox* include_mode_{};
    QCheckBox* whole_vector_{};
    std::array<QCheckBox*, 6> include_enabled_{};
    std::array<QPushButton*, 6> include_colors_{};
    QCheckBox* close_gap_{};
    QDoubleSpinBox* close_gap_mm_{};
    QSpinBox* close_gap_px_{};
    QSpinBox* color_margin_{};
    QCheckBox* use_light_line_{};
    QCheckBox* use_light_color_{};
    QCheckBox* stop_if_leaked_{};
    QCheckBox* fill_separated_{};
    QDoubleSpinBox* spread_width_mm_{};
    QSpinBox* spread_width_px_{};
    QComboBox* spread_effect_{};
    QCheckBox* spread_fixed_anchor_{};
    QLabel* policy_note_{};

    retas::IncludeFillSettings& active_include();
    void load();
    void persist() const;
    void refresh_controls();
    void update_color_buttons();
    void choose_custom_color(int index);
    void register_foreground(int index);
    void notify_changed();

public:
    enum class OptionState { Enabled = 1, Disabled = 2 };
    struct OptionResult { int legacy_result{}; bool changed{}; };

    explicit FillOptions(QWidget* parent = nullptr);
    ~FillOptions() override;

    // Returns settings that are safe to execute with the references currently
    // exposed by the Light Table. Persisted values stay intact while an
    // unavailable reference control is disabled.
    retas::FillSettings settings() const;
    void set_active_tool(const QString& tag);
    QString active_tool() const { return active_tool_; }
    // Public IDs, not provider-local 174xx IDs. Query is side-effect free;
    // native SPFL query support does not imply a mutating execute handler.
    OptionState option_state(std::uint32_t public_id) const;
    OptionResult execute_option(std::uint32_t public_id);
    void set_settings(const retas::FillSettings& settings);
    void set_foreground(retas::Pixel color);
    void set_light_references_available(bool line_available,
                                        bool color_available);

    std::function<void()> changed;
};

} // namespace paintman
