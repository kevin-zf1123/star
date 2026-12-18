#pragma once
#include <QWidget>
#include <QMouseEvent>
namespace paintman {
// A Qt client-area handle, independent of platform-specific native title drags.
// Mouse events stop here instead of beginning a canvas stroke underneath it.
class DocumentReturnHandle final : public QWidget {
  protected:
    void mousePressEvent(QMouseEvent *event) override { event->accept(); }
    void mouseMoveEvent(QMouseEvent *event) override { event->accept(); }
    void mouseReleaseEvent(QMouseEvent *event) override { event->accept(); }
    void mouseDoubleClickEvent(QMouseEvent *event) override { event->accept(); }

  public:
    using QWidget::QWidget;
};
} // namespace paintman
