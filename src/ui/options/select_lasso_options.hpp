#pragma once
#include "retas/document.hpp"
#include "retas/selection_tools.hpp"
#include <QWidget>
#include <functional>
class QComboBox;
class QCheckBox;
class QLabel;
namespace paintman {
class SelectLassoOptions final : public QWidget {
    retas::SelectLassoSettings settings_;
    QComboBox *form_{},*combine_{},*validation_{};
    QCheckBox* move_image_{};
    QLabel* note_{};
    void refresh_controls();
    void persist() const;
    void publish();
public:
    explicit SelectLassoOptions(QWidget* parent=nullptr);
    retas::SelectLassoSettings settings() const {return settings_;}
    void set_settings(retas::SelectLassoSettings);
    int option_state(std::uint32_t public_id) const;
    retas::CommandOutcome execute_option(std::uint32_t public_id);
    std::function<void()> changed;
};
}
