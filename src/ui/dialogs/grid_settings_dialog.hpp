#pragma once
#include "retas/document.hpp"
#include <QDialog>
#include <QLineEdit>
#include <QPointer>
#include <functional>

class QButtonGroup;
class QCheckBox;
class QDialogButtonBox;
class QLabel;

namespace paintman {
// Deliver numeric preview after Qt's line-control mutation has unwound. The
// callback is allowed to close the entire dialog, including this editor.
class GridTextInput : public QLineEdit {
    bool pending_{};
    unsigned event_depth_{};
    void flush();
protected:
    bool event(QEvent*) override;
public:
    GridTextInput(const QString&,QWidget*);
    std::function<void()> changed;
    std::function<void()> blurred;
    void setText(const QString&);
    void clear(){setText({});}
};
// The original controller keeps raw text separate from its parsed/clamped
// output and from the immutable empty-text fallback set at dialog creation.
class GridNumberEdit : public QWidget {
    bool integral_{};
    double fallback_{};
    GridTextInput* input_{};
    QPointer<QWidget> popup_,track_;
    int raw_{};
    bool dragging_{};
    struct Number {double value;bool valid;};
    Number number() const;
    int scale() const {return integral_?1:10;}
    void apply_raw(int raw);
    void open_popup();
    void track_point(double y);
    void publish();
    void validate();
protected:
    bool eventFilter(QObject*,QEvent*) override;
public:
    GridNumberEdit(bool integral,double initial,QWidget* parent=nullptr);
    std::function<void()> edited;
    double value() const;
    void setValue(double value);
    void stepBy(int steps,bool large=false);
    double minimum() const {return integral_?1:0.5;}
    double maximum() const {return integral_?10:5;}
    double singleStep() const {return integral_?1:0.1;}
    int decimals() const {return integral_?0:1;}
    QString suffix() const {return integral_?QString{}:QString(" cm");}
    GridTextInput* editor() const {return input_;}
};
class GridSettingsDialog : public QDialog {
    retas::BaseInfo page_;
    retas::GridSettings initial_;
    QCheckBox* move_origin_{};
    QButtonGroup* anchors_{};
    GridNumberEdit* spacing_{};
    GridNumberEdit* subdivisions_{};
    QDialogButtonBox* buttons_{};
    QLabel* status_{};
    bool preview_valid_{true};
    void publish();
public:
    GridSettingsDialog(const retas::GridState& grid,const retas::BaseInfo& page,QWidget* parent=nullptr);
    // Empty string means the live preview was applied. Returning an error
    // leaves OK disabled until a subsequent valid edit; callbacks may delete us.
    std::function<QString(const retas::GridSettings&,bool)> preview;
    void accept() override;
};
}
