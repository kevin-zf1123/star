#pragma once
#include "retas/pressure_setting.hpp"
#include <QDialog>
#include <QWidget>
#include <functional>
#include <memory>

namespace paintman {
class PressureCurveEditor final : public QWidget {
    std::shared_ptr<retas::PressureSetting> setting_;
    int selected_{-1};bool deleting_{};
    QRectF area() const;
    QPointF project(retas::PressureControlPoint) const;
    retas::PressureControlPoint unproject(QPointF) const;
    int hit(QPointF) const;
    void publish(retas::PressureSetting);
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
public:
    explicit PressureCurveEditor(std::shared_ptr<retas::PressureSetting>,QWidget* parent=nullptr);
    void set_setting(const retas::PressureSetting&); // keeps imported LUT
    const retas::PressureSetting& setting() const {return *setting_;}
    std::function<void()> changed;
};
class PressureDialog final : public QDialog {
    PressureCurveEditor* curve_{};
public:
    explicit PressureDialog(std::shared_ptr<retas::PressureSetting>,QWidget* parent=nullptr);
    void import_file(const QString&);
    void export_file(const QString&) const;
    PressureCurveEditor* editor() const {return curve_;}
};
}
