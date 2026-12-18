#pragma once
#include "retas/color_replace.hpp"
#include <QDialog>
#include <functional>

class QLabel;
class QLineEdit;
class QDragEnterEvent;
class QDropEvent;

namespace paintman {
class ColorReplaceSourceDialog final : public QDialog {
    QLineEdit* source_{};
    QLineEdit* destination_{};
    QLineEdit* output_{};
    QLabel* status_{};
    void choose_input(QLineEdit* edit,const QString& title);
    void choose_output();
protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
public:
    explicit ColorReplaceSourceDialog(QWidget* parent=nullptr);
    void set_paths(const QString& source,const QString& destination,const QString& output={});
    QString source_path() const;
    QString destination_path() const;
    QString output_path() const;
    bool generate_file(QString* error=nullptr);
    void set_status(const QString& text);
    std::function<void(retas::ColorReplaceRules)> generated;
};
}
