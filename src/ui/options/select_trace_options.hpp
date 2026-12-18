#pragma once
#include "retas/document.hpp"
#include "retas/selection_trace.hpp"
#include <QWidget>
#include <functional>
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QSpinBox;
namespace paintman {
// Native Trace overrides load/save with only its five derived fields. The six
// shared selection fields survive tool switches in memory, but are not persisted.
// Trace overrides the shared shortcut to cycle all four dialog combine choices.
class SelectTraceOptions final : public QWidget {
    retas::SelectTraceSettings settings_;
    bool active_{},use_mm_{};
    QFormLayout* form_{};
    QComboBox *units_{},*pattern_{},*combine_{},*validation_{};
    QDoubleSpinBox* width_mm_{};
    QSpinBox* width_px_{};
    QCheckBox *pressure_{},*sync_{},*move_image_{};
    void load();
    void persist() const;
    void refresh();
    void publish();
public:
    explicit SelectTraceOptions(QWidget* parent=nullptr);
    ~SelectTraceOptions() override;
    void save_preferences() const {if(active_)persist();}
    retas::SelectTraceSettings settings() const{return settings_;}
    void set_settings(const retas::SelectTraceSettings&);
    void set_active(bool);
    void set_use_mm(bool);
    bool use_mm() const{return use_mm_;}
    int option_state(std::uint32_t public_id) const;
    retas::CommandOutcome execute_option(std::uint32_t public_id);
    std::function<void()> changed;
};
}
