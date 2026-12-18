#include "theme.hpp"
#include <QApplication>
#include <QPalette>
#include <QStyleFactory>

namespace paintman {
namespace {
// Neutral grays only: a tinted surround shifts perceived cel colors.
constexpr auto kWindow = "#2f2f2f";
constexpr auto kPanel = "#383838";
constexpr auto kInput = "#232323";
constexpr auto kRaised = "#454545";
constexpr auto kBorder = "#1c1c1c";
constexpr auto kText = "#dcdcdc";
constexpr auto kMuted = "#9a9a9a";
constexpr auto kDisabled = "#6a6a6a";
constexpr auto kAccent = "#3d7fd9";

const char *style_sheet() {
    return R"(
QToolTip { color: #f0f0f0; background: #1b1b1b; border: 1px solid #5a5a5a; padding: 4px 6px; }
QMainWindow::separator { background: #1c1c1c; width: 1px; height: 1px; }
QMenuBar { background: #2f2f2f; }
QMenuBar::item { padding: 4px 9px; background: transparent; }
QMenuBar::item:selected { background: #454545; }
QMenu { background: #2b2b2b; border: 1px solid #1c1c1c; padding: 4px 0; }
QMenu::item { padding: 5px 28px 5px 22px; }
QMenu::item:selected { background: #3d7fd9; color: #ffffff; }
QMenu::item:disabled { color: #6a6a6a; }
QMenu::separator { height: 1px; background: #444444; margin: 4px 8px; }

QToolBar#main-toolbar { background: #2f2f2f; border: none; border-bottom: 1px solid #1c1c1c; padding: 3px 6px; spacing: 2px; }
QToolBar#main-toolbar::separator { background: #4a4a4a; width: 1px; margin: 5px 6px; }
QToolBar#main-toolbar QToolButton { border: 1px solid transparent; border-radius: 4px; padding: 4px; min-width: 20px; }
QToolBar#main-toolbar QToolButton:hover { background: #454545; }
QToolBar#main-toolbar QToolButton:pressed { background: #262626; }
QToolBar#main-toolbar QToolButton:checked { background: #3d7fd9; border-color: #2f67b4; }
QToolBar#main-toolbar QToolButton#toolbar-zoom, QToolBar#main-toolbar QToolButton#toolbar-cel {
    padding: 4px 8px; background: #232323; border: 1px solid #1c1c1c; color: #dcdcdc; }
QToolBar#main-toolbar QToolButton#toolbar-zoom::menu-indicator, QToolBar#main-toolbar QToolButton#toolbar-cel::menu-indicator { image: none; width: 0; }

QWidget#tool-palette QToolButton { border: 1px solid transparent; border-radius: 4px; padding: 0; }
QWidget#tool-palette QToolButton:hover { background: #454545; }
QWidget#tool-palette QToolButton:checked { background: #3d7fd9; border-color: #2f67b4; }
QFrame#tool-palette-separator { background: #4a4a4a; border: none; }

QTabBar#sidebar-panel-tabs { background: #2a2a2a; }
QTabBar#sidebar-panel-tabs::tab { background: #2a2a2a; color: #9a9a9a; border: none; border-right: 1px solid #1c1c1c;
    border-top: 2px solid transparent; padding: 2px 10px 4px 10px; min-width: 42px; }
QTabBar#sidebar-panel-tabs::tab:hover { color: #dcdcdc; }
QTabBar#sidebar-panel-tabs::tab:selected { background: #383838; color: #ffffff; border-top: 2px solid #3d7fd9; }
QTabWidget#tool-options-tabs::pane { border: none; }

QToolButton#sidebar-single-toggle, QToolButton#sidebar-double-toggle,
QToolButton#sidebar-group-fold, QToolButton#sidebar-group-menu { border: none; color: #9a9a9a; padding: 2px; }
QToolButton#sidebar-single-toggle:hover,
QToolButton#sidebar-double-toggle:hover, QToolButton#sidebar-group-fold:hover, QToolButton#sidebar-group-menu:hover { color: #ffffff; background: #454545; }
QToolButton[objectName^="sidebar-icon-"] { border: 1px solid transparent; border-radius: 4px; padding: 4px 0; color: #9a9a9a; font-size: 10px; }
QToolButton[objectName^="sidebar-icon-"]:hover { background: #454545; color: #ffffff; }
QWidget#sidebar-width-grip:hover { background: #3d7fd9; }
QDockWidget { titlebar-close-icon: none; }

QStatusBar { background: #2a2a2a; border-top: 1px solid #1c1c1c; color: #b8b8b8; }
QStatusBar::item { border: none; }
QStatusBar QLabel { color: #b8b8b8; padding: 0 8px; }
QStatusBar QLabel#status-tool { color: #ffffff; font-weight: 600; }

QScrollBar:vertical { background: #2a2a2a; width: 11px; margin: 0; }
QScrollBar:horizontal { background: #2a2a2a; height: 11px; margin: 0; }
QScrollBar::handle { background: #555555; border-radius: 4px; margin: 2px; }
QScrollBar::handle:vertical { min-height: 28px; }
QScrollBar::handle:horizontal { min-width: 28px; }
QScrollBar::handle:hover { background: #6e6e6e; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }

QWidget#start-page { background: #262626; }
QLabel#start-title { color: #f0f0f0; font-size: 22px; font-weight: 600; }
QLabel#start-subtitle, QLabel#start-section { color: #9a9a9a; }
QPushButton#start-action { text-align: left; padding: 9px 14px; border: 1px solid #1c1c1c; border-radius: 5px; background: #383838; }
QPushButton#start-action:hover { background: #454545; border-color: #3d7fd9; }
QPushButton#start-recent { text-align: left; padding: 5px 8px; border: none; border-radius: 4px; background: transparent; color: #dcdcdc; }
QPushButton#start-recent:hover { background: #3a3a3a; color: #ffffff; }
)";
}
} // namespace

void apply_theme(QApplication &app) {
    if (auto *fusion = QStyleFactory::create("Fusion"))
        app.setStyle(fusion);
    QPalette p;
    const QColor window(kWindow), panel(kPanel), input(kInput), raised(kRaised), text(kText), muted(kMuted),
        disabled(kDisabled), accent(kAccent);
    p.setColor(QPalette::Window, window);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, input);
    p.setColor(QPalette::AlternateBase, panel);
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::Button, raised);
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::BrightText, Qt::white);
    p.setColor(QPalette::ToolTipBase, QColor("#1b1b1b"));
    p.setColor(QPalette::ToolTipText, QColor("#f0f0f0"));
    p.setColor(QPalette::PlaceholderText, muted);
    p.setColor(QPalette::Highlight, accent);
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link, QColor("#6aa5f0"));
    p.setColor(QPalette::Light, QColor("#585858"));
    p.setColor(QPalette::Midlight, QColor("#4a4a4a"));
    p.setColor(QPalette::Mid, QColor("#3a3a3a"));
    p.setColor(QPalette::Dark, QColor(kBorder));
    p.setColor(QPalette::Shadow, QColor("#101010"));
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, disabled);
    p.setColor(QPalette::Disabled, QPalette::Highlight, QColor("#4a4a4a"));
    p.setColor(QPalette::Disabled, QPalette::HighlightedText, muted);
    app.setPalette(p);
    app.setStyleSheet(QString::fromUtf8(style_sheet()));
}
} // namespace paintman
