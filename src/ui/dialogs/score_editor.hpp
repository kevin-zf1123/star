#pragma once
#include "retas/score.hpp"
#include <QWidget>
#include <functional>
#include <memory>
class QComboBox;
class QTableView;
namespace paintman {
class ScoreTableModel;
class ScoreEditor final : public QWidget {
    std::shared_ptr<retas::ScoreDocument> document_;
    ScoreTableModel* model_{};
    QTableView* table_{};
    QComboBox* bank_{};
    std::array<int,2> horizontal_positions_{};
    void auto_input();
public:
    explicit ScoreEditor(std::shared_ptr<retas::ScoreDocument>,QWidget* parent=nullptr);
    const std::shared_ptr<retas::ScoreDocument>& document() const noexcept {return document_;}
    void refresh();
    bool finish_edit();
    bool has_pending_edit() const;
    std::function<void()> changed;
    std::function<void(const QString&)> error;
};
}
