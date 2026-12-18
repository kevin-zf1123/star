#pragma once
#include "retas/spuit.hpp"
#include <QWidget>
#include <functional>
class QButtonGroup;
namespace paintman {
class SpuitOptions final : public QWidget {
    retas::SpuitSettings settings_;
    QButtonGroup* sources_{};
    void refresh_controls();
    void persist() const;
    void publish();
public:
    explicit SpuitOptions(QWidget* parent=nullptr);
    retas::SpuitSettings settings() const {return settings_;}
    void set_settings(retas::SpuitSettings settings);
    int option_state(std::uint32_t public_id) const;
    retas::CommandOutcome execute_option(std::uint32_t public_id);
    std::function<void()> changed;
};
}
