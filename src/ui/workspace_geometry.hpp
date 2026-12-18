#pragma once
#include <QGuiApplication>
#include <QScreen>
#include <QWidget>
#include <QWindow>
#include <QPointer>
#include <QTimer>
#include <algorithm>

namespace paintman {
// All geometry is in Qt device-independent coordinates. Never multiply screen
// geometry by DPR: image backing-store pixels are a separate concern.
inline QRect bounded_workspace_geometry(QRect requested, const QRect &available) {
    if (!available.isValid())
        return requested;
    const QSize size(std::clamp(requested.width(), 1, available.width()),
                     std::clamp(requested.height(), 1, available.height()));
    return {QPoint(std::clamp(requested.x(), available.left(), available.right() - size.width() + 1),
                   std::clamp(requested.y(), available.top(), available.bottom() - size.height() + 1)),
            size};
}
inline void fit_workspace_window(QWidget *window, bool fully_contained = true) {
    if (!window || !window->isWindow() || window->isMinimized() || window->isFullScreen())
        return;
    auto *screen = window->screen();
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    if (!screen)
        return;
    const QRect available = screen->availableGeometry(), frame = window->frameGeometry(),
                geometry = window->geometry();
    if (!fully_contained) {
        bool intersects = false, title_reachable = false;
        for (auto *current : QGuiApplication::screens()) {
            intersects |= current->availableGeometry().intersects(frame);
            title_reachable |=
                current->availableGeometry().intersects(QRect(frame.topLeft(), QSize(frame.width(), 24)));
        }
        if (intersects && title_reachable && frame.width() <= available.width() &&
            frame.height() <= available.height())
            return;
    }
    const QMargins margins(geometry.left() - frame.left(), geometry.top() - frame.top(),
                           frame.right() - geometry.right(), frame.bottom() - geometry.bottom());
    const QRect client_available = available.marginsRemoved(margins);
    const auto target = bounded_workspace_geometry(geometry, client_available);
    if (target != geometry)
        window->setGeometry(target);
}
// Connections live with the window; a screen replacement replaces only the
// current-screen subscription. Geometry is adjusted after Qt updates its screen.
class WorkspaceScreenGuard final : public QObject {
    QPointer<QWidget> window_;
    QMetaObject::Connection available_, window_screen_;
    QPointer<QWindow> native_window_;
    bool pending_{};
    void schedule() {
        if (pending_)
            return;
        pending_ = true;
        QTimer::singleShot(0, this, [this] {
            pending_ = false;
            bind();
            if (window_)
                fit_workspace_window(window_);
        });
    }
    void bind() {
        QObject::disconnect(available_);
        if (window_ && window_->screen())
            available_ = connect(window_->screen(), &QScreen::availableGeometryChanged, this,
                                 [this](const QRect &) { schedule(); });
    }

  public:
    void rebind_window() {
        if (!window_)
            return;
        bind();
        if (native_window_ == window_->windowHandle())
            return;
        QObject::disconnect(window_screen_);
        native_window_ = window_->windowHandle();
        if (native_window_)
            window_screen_ =
                connect(native_window_, &QWindow::screenChanged, this, [this](QScreen *) { schedule(); });
    }
    explicit WorkspaceScreenGuard(QWidget *window) : QObject(window), window_(window) {
        setObjectName("workspace-screen-guard");
        rebind_window();
        connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this](QScreen *) { schedule(); });
    }
};
inline void watch_workspace_screen(QWidget *window) {
    if (!window || !window->windowHandle())
        return;
    if (auto *existing = dynamic_cast<WorkspaceScreenGuard *>(
            window->findChild<QObject *>("workspace-screen-guard", Qt::FindDirectChildrenOnly)))
        existing->rebind_window();
    else
        new WorkspaceScreenGuard(window);
}
} // namespace paintman
