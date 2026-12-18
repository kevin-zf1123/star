#pragma once
#include "retas/eraser_stroke.hpp"
#include <QWidget>
#include "retas/viewport.hpp"
#include <cstdint>
#include <array>
#include <functional>
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QSpinBox;
namespace paintman {
class StylosWidthField;
retas::EraserSettings current_stylos_eraser_settings();
class EraserOptions final : public QWidget {
    std::array<retas::EraserSettings,2> profiles_;
    int profile_{};
    bool stylos_{};
    retas::StylosInputPlatform width_platform_{retas::StylosInputPlatform::Win32};
    QComboBox* profiles_box_{};
    retas::EraserSettings& current(){return profiles_[profile_];}
    const retas::EraserSettings& current()const{return profiles_[profile_];}
    bool active_{};
    bool use_mm_{};
    QFormLayout* form_{};
    QComboBox* units_{};
    QSpinBox* width_px_{};
    StylosWidthField* width_mm_{};
    QCheckBox* pressure_{};
    QCheckBox* sync_{};
    QComboBox* pattern_{};
    QComboBox* vector_type_{};
    void load();
    void persist() const;
    void refresh();
    void notify_changed();
public:
    enum class OptionState { Enabled=1, Disabled=2 };
    struct OptionResult { int legacy_result{}; bool changed{}; };
    explicit EraserOptions(QWidget* parent=nullptr);
    ~EraserOptions() override;
    void save_preferences() const {if(active_)persist();}
    retas::EraserSettings settings() const { return current(); }
    void set_settings(const retas::EraserSettings&);
    void set_active(bool);
    void set_stylos_mode(bool);
    void set_stylos_mode(bool,retas::StylosInputPlatform);
    bool stylos_mode()const{return stylos_;}
    bool active() const { return active_; }
    void set_use_mm(bool);
    bool use_mm() const { return use_mm_; }
    OptionState option_state(std::uint32_t public_id) const;
    OptionResult execute_option(std::uint32_t public_id);
    OptionResult repeat_tool_shortcut();
    std::function<void()> changed;
};
}
