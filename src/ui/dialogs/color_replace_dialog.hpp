#pragma once
#include "retas/color_replace.hpp"
#include <QDialog>
#include <QTableWidget>
#include <QLabel>
#include <functional>

namespace paintman {
QString color_replace_extension_for_filter(const QString& selected_filter);
class ColorReplaceDialog : public QDialog {
    QTableWidget* table_{};
    QLabel* status_{};
    retas::ColorReplaceRules rules_;
    void refresh(int selected=-1);
    void assign_color(int row,int column,retas::Pixel color);
    void capture_current(int row,int column);
    void swap_rule(int row);
    void swap_all();
    void persist();
public:
    explicit ColorReplaceDialog(QWidget* parent=nullptr);
    ~ColorReplaceDialog() override;
    const retas::ColorReplaceRules& rules() const {return rules_;}
    void set_rules(retas::ColorReplaceRules rules);
    std::function<void(bool)> apply;
    std::function<void()> apply_sequence;
    std::function<retas::Pixel()> current_color;
    void set_status(const QString& text){status_->setText(text);}
};
}
