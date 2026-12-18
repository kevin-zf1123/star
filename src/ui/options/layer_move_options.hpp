#pragma once
#include "retas/layer_move.hpp"
#include <QWidget>
#include <functional>

class QButtonGroup;
namespace paintman {
class LayerMoveOptions final : public QWidget {
    retas::LayerMoveSettings settings_;
    QButtonGroup* targets_{};
    void publish();
public:
    explicit LayerMoveOptions(QWidget* parent=nullptr);
    retas::LayerMoveSettings settings() const {return settings_;}
    int option_state(std::uint32_t public_id) const;
    retas::CommandOutcome execute_option(std::uint32_t public_id);
    std::function<void()> changed;
};
}
