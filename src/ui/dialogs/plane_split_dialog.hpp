#pragma once

#include "retas/plane_operations.hpp"

#include <QDialog>

#include <functional>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;

namespace paintman {

class PlaneSplitDialog final : public QDialog {
    retas::PlaneSplitSettings settings_;
    QTableWidget* table_{};
    QComboBox* target_{};
    QCheckBox* other_colors_{};
    QCheckBox* specify_color_enabled_{};
    QPushButton* specify_color_{};
    QLabel* policy_{};
    QLabel* status_{};

    void load();
    void persist() const;
    void refresh(int selected = -1);
    void refresh_policy();
    void choose_row_color(int row);
    void capture_row_color(int row);
    void choose_specify_color();
    void capture_specify_color();

public:
    explicit PlaneSplitDialog(QWidget* parent = nullptr);
    ~PlaneSplitDialog() override;

    const retas::PlaneSplitSettings& settings() const { return settings_; }
    void set_settings(retas::PlaneSplitSettings settings);
    void set_status(const QString& text);

    std::function<retas::Pixel()> current_color;
    std::function<void(bool all_sequence)> apply;
};

} // namespace paintman
