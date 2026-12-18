#include "sidebar_workspace.hpp"
#include "icons.hpp"
#include "workspace_geometry.hpp"
#include <QAbstractButton>
#include <QApplication>
#include <QCloseEvent>
#include <QSplitter>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QKeyEvent>
#include <QMainWindow>
#include <QMenu>
#include <QMouseEvent>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QSettings>
#include <QStackedWidget>
#include <QStyle>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>
#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace paintman {
namespace {

class DragHeader final : public QWidget {
    QPoint start_;
    bool pressed_{};

  public:
    std::function<void()> drag;
    using QWidget::QWidget;
    // The group tab strip is the visible title. QDockWidget reserves the
    // title bar's size hint, so the retained drag source reports none.
    QSize sizeHint() const override { return {0, 0}; }
    QSize minimumSizeHint() const override { return {0, 0}; }

  protected:
    void mousePressEvent(QMouseEvent *e) override {
        pressed_ = e->button() == Qt::LeftButton;
        start_ = e->globalPosition().toPoint();
        e->accept();
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (pressed_ && (e->buttons() & Qt::LeftButton) &&
            (e->globalPosition().toPoint() - start_).manhattanLength() >= QApplication::startDragDistance()) {
            pressed_ = false;
            if (drag)
                drag();
        }
        e->accept();
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        pressed_ = false;
        e->accept();
    }
};
class PanelTabs final : public QTabBar {
    QPoint start_;
    QString pressed_;

  public:
    std::function<void(QString)> drag;
    using QTabBar::QTabBar;

  protected:
    void mousePressEvent(QMouseEvent *e) override {
        pressed_ =
            e->button() == Qt::LeftButton ? tabData(tabAt(e->position().toPoint())).toString() : QString{};
        start_ = e->globalPosition().toPoint();
        QTabBar::mousePressEvent(e);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (!pressed_.isEmpty() && (e->buttons() & Qt::LeftButton) &&
            (e->globalPosition().toPoint() - start_).manhattanLength() >= QApplication::startDragDistance()) {
            const auto panel = std::exchange(pressed_, {});
            if (drag)
                drag(panel);
            return;
        }
        QTabBar::mouseMoveEvent(e);
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        pressed_.clear();
        QTabBar::mouseReleaseEvent(e);
    }
};
class WidthGrip final : public QWidget {
    QPoint start_;
    int width_{};
    bool pressed_{};

  public:
    std::function<int()> current_width;
    std::function<void(int)> resize_width;
    bool right_side{};
    explicit WidthGrip(QWidget *parent) : QWidget(parent) {
        setFixedWidth(6);
        setCursor(Qt::SizeHorCursor);
        setToolTip("拖动调整此列宽度");
        setStyleSheet("background: palette(mid);");
    }

  protected:
    void mousePressEvent(QMouseEvent *e) override {
        pressed_ = e->button() == Qt::LeftButton;
        start_ = e->globalPosition().toPoint();
        width_ = current_width ? current_width() : 220;
        e->accept();
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (pressed_ && (e->buttons() & Qt::LeftButton) && resize_width)
            resize_width(width_ + (right_side ? -1 : 1) * (e->globalPosition().toPoint().x() - start_.x()));
        e->accept();
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        pressed_ = false;
        e->accept();
    }
};
QToolButton *tool_button(QWidget *parent, const QString &text, const QString &tip) {
    auto *b = new QToolButton(parent);
    b->setText(text);
    b->setToolTip(tip);
    b->setAutoRaise(true);
    return b;
}
QJsonArray rectangle(QRect r) { return {r.x(), r.y(), r.width(), r.height()}; }
QRect rectangle(const QJsonValue &value) {
    const auto a = value.toArray();
    return a.size() == 4 ? QRect(a[0].toInt(), a[1].toInt(), a[2].toInt(), a[3].toInt()) : QRect{};
}
} // namespace
struct SidebarWorkspace::Impl {
    struct Panel {
        QPointer<QDockWidget> dock;
        QString column;
        QString group;
        bool open{};
        QList<QPointer<QAction>> actions;
    };
    struct Group {
        QWidget *widget{};
        PanelTabs *tabs{};
        QStackedWidget *stack{};
        QScrollArea *scroll{};
        QToolButton *fold{};
    };
    struct Column {
        SidebarColumnState state;
        int automatic_mode{-1};
        QPointer<QDockWidget> dock;
        QToolButton *single{};
        QToolButton *dual{};
        QLabel *handle{};
        QSplitter *expanded{};
        QScrollArea *icons{};
        QStackedWidget *modes{};
        WidthGrip *grip{};
        std::map<QString, Group> groups;
    };
    SidebarWorkspace *owner;
    QMainWindow *window;
    std::map<QString, Panel> panels;
    std::map<QString, Column> columns;
    QStringList order;
    bool applying{}, locked{}, temporary{}, prune_pending{}, adapt_pending{};
    bool sizes_ready{}, sizes_pending{};
    quint64 drag_serial{};
    unsigned next_column{}, next_group{};
    QString dragging, drag_column, drag_group;
    QPointer<QWidget> drag_source;
    QPointer<QDockWidget> drag_panel;
    explicit Impl(SidebarWorkspace *o, QMainWindow *w) : owner(o), window(w) {}
    SidebarMode effective(const Column &c) const {
        return temporary               ? SidebarMode::Collapsed
               : c.automatic_mode >= 0 ? SidebarMode(c.automatic_mode)
                                       : c.state.mode;
    }
    void schedule_adapt() {
        if (adapt_pending)
            return;
        adapt_pending = true;
        QTimer::singleShot(0, owner, [this] {
            adapt_pending = false;
            int budget = std::max(36, window->width() - 160), needed = 0;
            std::map<QString, int> modes;
            for (const auto &id : order) {
                auto &c = columns.at(id);
                if (c.dock->isFloating() || c.state.panels.isEmpty())
                    continue;
                bool open = false;
                for (const auto &p : c.state.panels)
                    open |= panels.at(p).open;
                if (!open)
                    continue;
                modes[id] = int(c.state.mode);
                needed += (c.state.mode == SidebarMode::Expanded ? c.state.expanded_width
                           : c.state.mode == SidebarMode::Icons  ? 48
                                                                 : 18) +
                          6;
            }
            for (auto it = order.crbegin(); it != order.crend() && needed > budget; ++it)
                if (modes.contains(*it) && modes[*it] == 0) {
                    needed -= columns.at(*it).state.expanded_width - 48;
                    modes[*it] = 1;
                }
            for (auto it = order.crbegin(); it != order.crend() && needed > budget; ++it)
                if (modes.contains(*it) && modes[*it] == 1) {
                    needed -= 30;
                    modes[*it] = 2;
                }
            QScopedValueRollback guard(applying, true);
            bool changed = false;
            for (auto &[id, c] : columns) {
                const int mode = modes.contains(id) && modes[id] != int(c.state.mode) ? modes[id] : -1;
                if (c.automatic_mode != mode) {
                    c.automatic_mode = mode;
                    changed = true;
                    render_column(id);
                }
            }
            if (changed) {
                // Resize every docked column after all mode constraints are final.
                // Keep native floating sizes and manually resized group heights.
                restore_all_sizes(false, false);
                const auto callback = owner->presentation_changed;
                if (callback)
                    callback();
            }
        });
    }
    void cancel_drag() {
        ++drag_serial;
        dragging.clear();
        drag_source.clear();
        drag_panel.clear();
    }
    void schedule_prune() {
        if (prune_pending)
            return;
        prune_pending = true;
        QTimer::singleShot(0, owner, [this] {
            prune_pending = false;
            if (!dragging.isEmpty() || QApplication::activePopupWidget())
                return;
            QScopedValueRollback guard(applying, true);
            for (auto it = columns.begin(); it != columns.end();) {
                auto &c = it->second;
                c.state.groups.removeIf([](const SidebarGroupState &g) { return g.panels.isEmpty(); });
                for (auto group = c.groups.begin(); group != c.groups.end();) {
                    if (!group_state(c, group->first)) {
                        group->second.widget->hide();
                        group->second.widget->deleteLater();
                        group = c.groups.erase(group);
                    } else
                        ++group;
                }
                collect(c);
                if (c.state.panels.isEmpty()) {
                    const auto id = it->first;
                    window->removeDockWidget(c.dock);
                    c.dock->hide();
                    c.dock->deleteLater();
                    order.removeAll(id);
                    it = columns.erase(it);
                } else
                    ++it;
            }
        });
    }
    void collect(Column &c) {
        c.state.panels.clear();
        for (const auto &g : c.state.groups)
            c.state.panels.append(g.panels);
    }
    SidebarGroupState &new_group(Column &c, int index = -1) {
        SidebarGroupState g;
        bool used;
        do {
            g.id = QString("group-%1").arg(++next_group);
            used = false;
            for (const auto &[id, column] : columns) {
                used |= column.groups.contains(g.id);
                for (const auto &group : column.state.groups)
                    used |= group.id == g.id;
            }
        } while (used);
        if (index < 0 || index > c.state.groups.size())
            index = c.state.groups.size();
        c.state.groups.insert(index, g);
        return c.state.groups[index];
    }
    SidebarGroupState *group_state(Column &c, const QString &id) {
        for (auto &g : c.state.groups)
            if (g.id == id)
                return &g;
        return nullptr;
    }
    void align_grip(Column &column) {
        column.grip->right_side = column.state.side == Qt::RightDockWidgetArea;
        auto *layout = static_cast<QHBoxLayout *>(column.dock->widget()->layout());
        layout->removeWidget(column.grip);
        layout->insertWidget(column.grip->right_side ? 0 : 1, column.grip);
    }
    void create_column(const QString &id, Qt::DockWidgetArea side, int index = -1) {
        if (columns.contains(id))
            return;
        for (auto &[key, column] : columns)
            snapshot_sizes(column);
        schedule_sizes();
        Column c;
        c.state.id = id;
        c.state.side = side;
        auto *dock = new QDockWidget(window);
        c.dock = dock;
        dock->setObjectName("sidebar-column-" + id);
        dock->setWindowTitle("面板列");
        dock->setMinimumHeight(40);
        auto *title = new QWidget(dock);
        auto *row = new QHBoxLayout(title);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(0);
        c.single = tool_button(title, "‹", "展开／图标栏");
        c.single->setObjectName("sidebar-single-toggle");
        c.dual = tool_button(title, "«", "收起为细栏／恢复");
        c.dual->setObjectName("sidebar-double-toggle");
        c.handle = new QLabel("⋮", title);
        c.handle->setAlignment(Qt::AlignCenter);
        c.handle->setToolTip("通过面板标题拖动分组或新建列");
        row->addWidget(c.single);
        row->addWidget(c.handle, 1);
        row->addWidget(c.dual);
        dock->setTitleBarWidget(title);
        auto *body = new QWidget(dock);
        auto *horizontal = new QHBoxLayout(body);
        horizontal->setContentsMargins(0, 0, 0, 0);
        horizontal->setSpacing(0);
        c.modes = new QStackedWidget(body);
        c.modes->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        c.modes->setMinimumSize(0, 0);
        c.expanded = new QSplitter(Qt::Vertical, c.modes);
        c.expanded->setObjectName("sidebar-groups");
        c.expanded->setChildrenCollapsible(false);
        c.expanded->setHandleWidth(6);
        c.expanded->setMinimumSize(0, 0);
        c.expanded->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        auto *groups_scroll = new QScrollArea(c.modes);
        groups_scroll->setObjectName("sidebar-groups-scroll");
        groups_scroll->setWidgetResizable(true);
        groups_scroll->setMinimumSize(0, 0);
        groups_scroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        groups_scroll->setFrameShape(QFrame::NoFrame);
        groups_scroll->setWidget(c.expanded);
        c.modes->addWidget(groups_scroll);
        c.icons = new QScrollArea(c.modes);
        c.icons->setWidgetResizable(true);
        c.icons->setMinimumSize(0, 0);
        c.icons->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        c.icons->setFrameShape(QFrame::NoFrame);
        c.modes->addWidget(c.icons);
        c.modes->addWidget(new QWidget(c.modes));
        c.grip = new WidthGrip(body);
        c.grip->setObjectName("sidebar-width-grip");
        c.grip->right_side = side == Qt::RightDockWidgetArea;
        if (c.grip->right_side)
            horizontal->addWidget(c.grip);
        horizontal->addWidget(c.modes, 1);
        if (!c.grip->right_side)
            horizontal->addWidget(c.grip);
        dock->setWidget(body);
        columns.emplace(id, c);
        if (index < 0 || index > order.size())
            order.append(id);
        else
            order.insert(index, id);
        window->addDockWidget(side, dock);
        QDockWidget *previous{};
        for (const auto &other : order) {
            if (other == id)
                break;
            if (columns.at(other).state.side == side && !columns.at(other).dock->isFloating())
                previous = columns.at(other).dock;
        }
        if (previous)
            window->splitDockWidget(previous, dock, Qt::Horizontal);
        QObject::connect(c.single, &QToolButton::clicked, owner, [this, id] { owner->toggle_single(id); });
        QObject::connect(c.dual, &QToolButton::clicked, owner, [this, id] { owner->toggle_double(id); });
        c.grip->current_width = [this, id] { return columns.at(id).dock->width(); };
        c.grip->resize_width = [this, id](int width) { owner->resize_column(id, width); };
        QObject::connect(dock, &QDockWidget::dockLocationChanged, owner, [this, id](Qt::DockWidgetArea side) {
            if (applying || side == Qt::NoDockWidgetArea)
                return;
            columns.at(id).state.side = side;
            align_grip(columns.at(id));
        });
        QObject::connect(dock, &QDockWidget::topLevelChanged, owner, [this, id](bool floating) {
            if (applying)
                return;
            columns.at(id).state.floating = floating;
            if (floating)
                QTimer::singleShot(0, owner, [this, id] {
                    if (columns.contains(id))
                        fit_workspace_window(columns.at(id).dock);
                });
        });
        dock->installEventFilter(owner);
    }
    Group &make_group(Column &c, const SidebarGroupState &state, int index) {
        auto it = c.groups.find(state.id);
        if (it != c.groups.end()) {
            if (c.expanded->indexOf(it->second.widget) != index)
                c.expanded->insertWidget(index, it->second.widget);
            return it->second;
        }
        Group g;
        g.widget = new QWidget(c.expanded);
        g.widget->setObjectName("sidebar-group-" + state.id);
        g.widget->setMinimumSize(0, 24);
        g.widget->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        auto *layout = new QVBoxLayout(g.widget);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        g.tabs = new PanelTabs(g.widget);
        g.tabs->setObjectName("sidebar-panel-tabs");
        g.tabs->setToolTip("拖动面板：面板中央合并标签，上下分组，左右新建列，拖离面板浮动");
        g.tabs->setExpanding(false);
        g.tabs->setUsesScrollButtons(true);
        g.tabs->setElideMode(Qt::ElideRight);
        g.tabs->setDocumentMode(true);
        g.tabs->setMinimumWidth(0);
        g.tabs->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        // The tab strip is the only title a panel has. A fixed height keeps it
        // visible when tabs arrive after the first layout pass of an empty bar.
        g.tabs->setFixedHeight(24);
        auto *scroll = new QScrollArea(g.widget);
        g.scroll = scroll;
        scroll->setObjectName("sidebar-panel-scroll");
        scroll->setWidgetResizable(true);
        scroll->setMinimumSize(0, 0);
        scroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        scroll->setFrameShape(QFrame::NoFrame);
        g.stack = new QStackedWidget;
        scroll->setWidget(g.stack);
        auto *header = new QWidget(g.widget);
        auto *header_layout = new QHBoxLayout(header);
        header_layout->setContentsMargins(0, 0, 0, 0);
        header_layout->setSpacing(0);
        g.fold = tool_button(header, "⌄", "收起／展开此分组");
        g.fold->setObjectName("sidebar-group-fold");
        g.fold->setFixedSize(20, 24);
        header_layout->addWidget(g.fold);
        header_layout->addWidget(g.tabs, 1);
        // One menu button per group replaces the per-panel title row, so a
        // panel spends a single line on chrome.
        auto *group_menu = tool_button(header, "☰", "面板功能菜单");
        group_menu->setObjectName("sidebar-group-menu");
        group_menu->setIcon(themed_icon("menu"));
        group_menu->setIconSize({14, 14});
        group_menu->setToolButtonStyle(Qt::ToolButtonIconOnly);
        group_menu->setFixedSize(22, 24);
        header_layout->addWidget(group_menu);
        QObject::connect(group_menu, &QToolButton::clicked, owner,
                         [this, column = c.state.id, group = state.id, group_menu] {
                             if (auto *state = group_state(columns.at(column), group);
                                 state && !state->active_panel.isEmpty())
                                 panel_menu(state->active_panel, group_menu);
                         });
        layout->addWidget(header);
        QObject::connect(g.fold, &QToolButton::clicked, owner, [this, column = c.state.id, group = state.id] {
            if (auto *state = group_state(columns.at(column), group))
                owner->set_group_collapsed(column, group, !state->collapsed);
        });
        layout->addWidget(scroll, 1);
        c.expanded->insertWidget(index, g.widget);
        const auto column = c.state.id, group = state.id;
        auto *tabs = g.tabs;
        QObject::connect(tabs, &QTabBar::currentChanged, owner, [this, tabs](int index) {
            if (!applying) {
                const auto panel = tabs->tabData(index).toString();
                if (!panel.isEmpty())
                    owner->reveal_panel(panel);
            }
        });
        tabs->drag = [this, tabs](QString panel) { owner->begin_panel_drag(panel, tabs); };
        return c.groups.emplace(group, g).first->second;
    }
    void snapshot_sizes(Column &c) {
        if ((!sizes_ready && !c.dock->isFloating()) || !c.dock->isVisible() ||
            effective(c) != SidebarMode::Expanded)
            return;
        c.state.expanded_width = std::max(96, c.dock->width());
        const auto sizes = c.expanded->sizes();
        for (int i = 0; i < c.expanded->count(); ++i)
            for (auto &state : c.state.groups)
                if (c.groups.contains(state.id) && c.groups.at(state.id).widget == c.expanded->widget(i) &&
                    sizes.value(i) > 0 && !state.collapsed)
                    state.height = sizes[i];
    }
    void render_column(const QString &id) {
        auto &c = columns.at(id);
        QScopedValueRollback guard(applying, true);
        collect(c);
        bool any_open = false;
        for (auto &[key, g] : c.groups)
            if (!group_state(c, key))
                g.widget->hide();
        int index = 0;
        for (auto &state : c.state.groups) {
            auto &g = make_group(c, state, index++);
            QStringList open;
            for (const auto &p : state.panels)
                if (panels.contains(p) && panels.at(p).open)
                    open.append(p);
            if (!open.contains(state.active_panel))
                state.active_panel = open.value(0);
            any_open |= !open.isEmpty();
            QStringList current;
            for (int i = 0; i < g.tabs->count(); ++i)
                current.append(g.tabs->tabData(i).toString());
            if (current != open) {
                while (g.tabs->count())
                    g.tabs->removeTab(0);
                for (const auto &p : open) {
                    const int tab = g.tabs->addTab(panels.at(p).dock->windowTitle());
                    g.tabs->setTabData(tab, p);
                }
            }
            for (const auto &p : state.panels) {
                auto *dock = panels.at(p).dock.data();
                if (!dock)
                    continue;
                if (g.stack->indexOf(dock) < 0) {
                    window->removeDockWidget(dock);
                    dock->setParent(g.stack, Qt::Widget);
                    g.stack->addWidget(dock);
                }
                dock->setVisible(p == state.active_panel && panels.at(p).open);
            }
            for (int tab = 0; tab < open.size(); ++tab)
                g.tabs->setTabText(tab, panels.at(open[tab]).dock->windowTitle());
            g.tabs->setCurrentIndex(open.indexOf(state.active_panel));
            if (!state.active_panel.isEmpty())
                g.stack->setCurrentWidget(panels.at(state.active_panel).dock);
            g.scroll->setVisible(!state.collapsed);
            g.fold->setText(state.collapsed ? "›" : "⌄");
            g.widget->setMinimumHeight(24);
            g.widget->setMaximumHeight(state.collapsed ? 24 : QWIDGETSIZE_MAX);
            g.widget->setVisible(!open.isEmpty());
        }
        const auto membership = c.state.panels.join('\n');
        if (c.icons->property("members").toString() != membership) {
            auto *rail = new QWidget;
            auto *layout = new QVBoxLayout(rail);
            layout->setContentsMargins(1, 2, 1, 2);
            layout->setSpacing(2);
            for (const auto &p : c.state.panels) {
                const auto caption = p.startsWith("WINDOW_COLORCHART_") ? p.right(1)
                                     : p == "WINDOW_TOOLOPTION"         ? QString("选项")
                                                                : panels.at(p).dock->windowTitle().left(2);
                auto *b = tool_button(rail, caption, panels.at(p).dock->windowTitle());
                b->setObjectName("sidebar-icon-" + p);
                const auto icon = panel_icon(p);
                b->setIcon(icon.isNull() ? window->style()->standardIcon(QStyle::SP_FileDialogDetailedView) : icon);
                b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
                b->setIconSize({18, 18});
                layout->addWidget(b);
                QObject::connect(b, &QToolButton::clicked, owner, [this, p] { owner->reveal_panel(p); });
            }
            layout->addStretch();
            c.icons->setWidget(rail);
            c.icons->setProperty("members", membership);
        }
        const auto mode = effective(c);
        c.modes->setCurrentIndex(int(mode));
        c.single->setVisible(mode != SidebarMode::Collapsed);
        c.handle->setVisible(mode == SidebarMode::Expanded);
        c.grip->setVisible(mode == SidebarMode::Expanded);
        const bool right = c.state.side == Qt::RightDockWidgetArea;
        c.single->setText(mode == SidebarMode::Expanded ? (right ? "›" : "‹") : (right ? "‹" : "›"));
        c.dual->setText(mode == SidebarMode::Collapsed ? (right ? "«" : "»") : (right ? "»" : "«"));
        c.single->setFixedWidth(20);
        c.dual->setFixedWidth(mode == SidebarMode::Collapsed ? 16 : 20);
        if (mode == SidebarMode::Expanded) {
            c.dock->setMinimumWidth(96);
            c.dock->setMaximumWidth(QWIDGETSIZE_MAX);
        } else
            c.dock->setFixedWidth(mode == SidebarMode::Icons ? 48 : 18);
        // Only our one-dimensional column/group broker can change topology.
        // Native title dragging could otherwise create unpersisted vertical docks.
        c.dock->setFeatures(QDockWidget::NoDockWidgetFeatures);
        c.dock->setAllowedAreas(Qt::NoDockWidgetArea);
        c.dock->setVisible(any_open);
    }
    void render_all() {
        for (const auto &id : order)
            render_column(id);
    }
    void restore_sizes(Column &c) {
        if (effective(c) != SidebarMode::Expanded)
            return;
        if (c.dock->isFloating())
            c.dock->resize(c.state.expanded_width, c.dock->height());
        else
            restore_all_sizes();
        QList<int> sizes;
        for (const auto &state : c.state.groups)
            sizes.append(state.collapsed ? 24 : state.height);
        c.expanded->setSizes(sizes);
    }
    void restore_all_sizes(bool include_floating = false, bool restore_heights = true) {
        window->layout()->activate();
        QList<QDockWidget *> docks;
        QList<int> widths;
        for (auto &[id, c] : columns) {
            if (!c.dock->isVisible())
                continue;
            const auto mode = effective(c);
            if (c.dock->isFloating()) {
                if (include_floating)
                    restore_sizes(c);
            } else {
                docks.append(c.dock);
                widths.append(mode == SidebarMode::Expanded ? c.state.expanded_width
                              : mode == SidebarMode::Icons ? 48 : 18);
                if (restore_heights) {
                    QList<int> heights;
                    for (const auto &group : c.state.groups)
                        heights.append(group.collapsed ? 24 : group.height);
                    c.expanded->setSizes(heights);
                }
            }
        }
        if (!docks.isEmpty())
            window->resizeDocks(docks, widths, Qt::Horizontal);
        window->layout()->activate();
    }
    void schedule_sizes() {
        // A subsequent splitDockWidget may replace a previously sized layout
        // item. Apply preferences after topology and first-show layout finish;
        // never capture their temporary minimum widths as user preferences.
        sizes_ready = false;
        if (sizes_pending)
            return;
        sizes_pending = true;
        QTimer::singleShot(0, owner, [this] {
            sizes_pending = false;
            if (!window->isVisible())
                return;
            QScopedValueRollback guard(applying, true);
            restore_all_sizes();
            sizes_ready = true;
        });
    }
    void panel_menu(const QString &id, QWidget *anchor) {
        QPointer<SidebarWorkspace> alive(owner);
        QPointer<QWidget> place(anchor);
        owner->reveal_panel(id);
        if (!alive || !place || !panels.contains(id) || !panels.at(id).dock)
            return;
        // A parentless stack popup cannot be deleted by a panel regrouping action.
        QMenu menu;
        std::set<QAction *> seen;
        std::set<QString> labels;
        const auto actions = panels.at(id).actions;
        const QPointer<QDockWidget> dock = panels.at(id).dock;
        for (const auto &guarded : actions)
            if (auto *action = guarded.data(); action && seen.insert(action).second) {
                menu.addAction(action);
                labels.insert(action->text().remove('&'));
            }
        for (auto *button : dock->widget()->findChildren<QAbstractButton *>()) {
            QString label = button->text().remove('&');
            if (label.isEmpty())
                label = button->toolTip();
            if (label.isEmpty())
                continue;
            if (auto *tool = qobject_cast<QToolButton *>(button); tool && tool->defaultAction()) {
                if (seen.insert(tool->defaultAction()).second)
                    menu.addAction(tool->defaultAction());
                continue;
            }
            if (!labels.insert(label).second)
                continue;
            auto *action = menu.addAction(label);
            action->setEnabled(button->isEnabled());
            action->setCheckable(button->isCheckable());
            action->setChecked(button->isChecked());
            QPointer<QAbstractButton> guarded(button);
            QObject::connect(action, &QAction::triggered, &menu, [guarded] {
                if (guarded)
                    guarded->click();
            });
        }
        menu.addSeparator();
        auto *floating = menu.addAction("拖出为独立面板");
        floating->setEnabled(!locked);
        QObject::connect(floating, &QAction::triggered, &menu, [alive, id] {
            if (alive)
                alive->float_panel(id, QCursor::pos());
        });
        auto *close = menu.addAction("关闭面板");
        QObject::connect(close, &QAction::triggered, &menu, [alive, id] {
            if (alive)
                alive->close_panel(id);
        });
        menu.exec(place->mapToGlobal(QPoint(0, place->height())));
        if (alive)
            schedule_prune();
    }
    void drop_panel(const QString &panel, QPoint global) {
        auto *hit = QApplication::widgetAt(global);
        for (const auto &id : order) {
            auto &c = columns.at(id);
            if (!c.dock->isVisible() || !hit || (hit != c.dock && !c.dock->isAncestorOf(hit)))
                continue;
            const auto local = c.dock->mapFromGlobal(global);
            if (!c.dock->rect().contains(local))
                continue;
            if (local.x() < 14 || local.x() > c.dock->width() - 14) {
                const auto target =
                    owner->add_column(c.state.side, order.indexOf(id) + (local.x() < 14 ? 0 : 1));
                owner->move_panel(panel, target);
                return;
            }
            for (const auto &state : c.state.groups) {
                auto &g = c.groups.at(state.id);
                if (!g.widget->isVisible())
                    continue;
                const auto point = g.widget->mapFromGlobal(global);
                if (!g.widget->rect().contains(point))
                    continue;
                if (point.y() < 18 || point.y() > g.widget->height() - 18)
                    owner->split_panel(panel, id, state.id, point.y() >= 18);
                else {
                    const int tab = g.tabs->tabAt(g.tabs->mapFromGlobal(global));
                    owner->move_panel_to_group(panel, id, state.id, tab);
                }
                return;
            }
            owner->move_panel(panel, id);
            return;
        }
        const auto local = window->mapFromGlobal(global);
        if (hit && hit->window() == window && window->rect().contains(local) &&
            (local.x() < 36 || local.x() > window->width() - 36)) {
            const auto id =
                owner->add_column(local.x() < 36 ? Qt::LeftDockWidgetArea : Qt::RightDockWidgetArea);
            owner->move_panel(panel, id);
            return;
        }
        // A release away from docking targets also tears off inside a maximized
        // main window or over another drawing window. The screen edge is not
        // a prerequisite for detaching a panel.
        owner->float_panel(panel, global);
    }
};
SidebarWorkspace::SidebarWorkspace(QMainWindow *w) : QObject(w), impl_(std::make_unique<Impl>(this, w)) {
    setObjectName("sidebar-workspace");
    qApp->installEventFilter(this);
}
SidebarWorkspace::~SidebarWorkspace() { qApp->removeEventFilter(this); }
void SidebarWorkspace::register_panel(QString id, QDockWidget *dock, bool open, QString column,
                                      Qt::DockWidgetArea side, int default_height) {
    if (impl_->panels.contains(id))
        return;
    impl_->create_column(column, side);
    auto &c = impl_->columns.at(column);
    auto &group = impl_->new_group(c);
    group.panels.append(id);
    group.active_panel = id;
    group.height = default_height;
    impl_->panels.emplace(id, Impl::Panel{dock, column, group.id, open, {}});
    auto *header = new DragHeader(dock);
    header->setObjectName("sidebar-panel-header");
    header->setToolTip("拖动面板：面板中央合并标签，上下分组，左右新建列，拖离面板浮动");
    auto *row = new QHBoxLayout(header);
    row->setContentsMargins(4, 0, 0, 0);
    auto *title = new QLabel(dock->windowTitle(), header);
    title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    row->addWidget(title, 1);
    auto *menu = tool_button(header, "☰", "面板功能菜单");
    menu->setObjectName("sidebar-panel-menu");
    menu->setIcon(themed_icon("menu"));
    menu->setIconSize({14, 14});
    menu->setToolButtonStyle(Qt::ToolButtonIconOnly);
    row->addWidget(menu);
    dock->setTitleBarWidget(header);
    header->setFixedHeight(0);
    header->drag = [this, id, header] { begin_panel_drag(id, header); };
    connect(menu, &QToolButton::clicked, this, [this, id, menu] { impl_->panel_menu(id, menu); });
    connect(dock, &QDockWidget::windowTitleChanged, this, [this, id, title](const QString &text) {
        title->setText(text);
        if (!impl_->applying)
            impl_->render_column(impl_->panels.at(id).column);
    });
    dock->setFeatures(QDockWidget::NoDockWidgetFeatures);
    dock->setAllowedAreas(Qt::NoDockWidgetArea);
    dock->installEventFilter(this);
    impl_->render_column(column);
}
QStringList SidebarWorkspace::column_ids() const { return impl_->order; }
SidebarColumnState SidebarWorkspace::column_state(const QString &id) const {
    auto it = impl_->columns.find(id);
    return it == impl_->columns.end() ? SidebarColumnState{} : it->second.state;
}
QDockWidget *SidebarWorkspace::column_widget(const QString &id) const {
    auto it = impl_->columns.find(id);
    return it == impl_->columns.end() ? nullptr : it->second.dock.data();
}
QString SidebarWorkspace::panel_column(const QString &id) const {
    auto it = impl_->panels.find(id);
    return it == impl_->panels.end() ? QString{} : it->second.column;
}
bool SidebarWorkspace::panel_open(const QString &id) const {
    auto it = impl_->panels.find(id);
    return it != impl_->panels.end() && it->second.open;
}
bool SidebarWorkspace::panel_presented(const QString &id) const {
    auto it = impl_->panels.find(id);
    if (it == impl_->panels.end() || !it->second.open || impl_->temporary)
        return false;
    const auto &c = impl_->columns.at(it->second.column);
    for (const auto &g : c.state.groups)
        if (g.active_panel == id)
            return impl_->effective(c) == SidebarMode::Expanded && !g.collapsed && c.dock->isVisible();
    return false;
}
void SidebarWorkspace::reveal_panel(const QString &id) {
    if (!impl_->panels.contains(id))
        return;
    QPointer<SidebarWorkspace> initial_alive(this);
    if (impl_->temporary)
        toggle_temporarily_hidden();
    if (!initial_alive)
        return;
    auto &p = impl_->panels.at(id);
    const bool opened = !p.open;
    p.open = true;
    auto &c = impl_->columns.at(p.column);
    const bool expanding = !c.dock->isVisible() || impl_->effective(c) != SidebarMode::Expanded;
    impl_->snapshot_sizes(c);
    c.automatic_mode = -1;
    c.state.active_panel = id;
    impl_->group_state(c, p.group)->active_panel = id;
    impl_->group_state(c, p.group)->collapsed = false;
    c.state.mode = SidebarMode::Expanded;
    impl_->render_column(p.column);
    if (expanding)
        impl_->restore_sizes(c);
    c.dock->raise();
    QPointer<SidebarWorkspace> alive(this);
    const auto changed = panel_open_changed;
    if (opened && changed)
        changed(id, true);
    if (!alive || !panel_open(id) || !panel_presented(id))
        return;
    const auto activated = panel_activated;
    if (activated)
        activated(id);
}
void SidebarWorkspace::close_panel(const QString &id) {
    if (!panel_open(id))
        return;
    if (impl_->dragging == id)
        impl_->cancel_drag();
    auto &p = impl_->panels.at(id);
    p.open = false;
    impl_->render_column(p.column);
    const auto changed = panel_open_changed;
    if (changed)
        changed(id, false);
}
QString SidebarWorkspace::add_column(Qt::DockWidgetArea side, int index) {
    if (impl_->locked)
        return {};
    QString id;
    do {
        id = QString("column-%1").arg(++impl_->next_column);
    } while (impl_->columns.contains(id));
    impl_->create_column(id, side, index);
    return id;
}
bool SidebarWorkspace::move_panel(const QString &id, const QString &column, int index) {
    if (impl_->locked || !impl_->columns.contains(column) || !impl_->panels.contains(id))
        return false;
    auto &c = impl_->columns.at(column);
    if (c.state.groups.isEmpty())
        impl_->new_group(c);
    return move_panel_to_group(id, column, c.state.groups.front().id, index);
}
bool SidebarWorkspace::move_panel_to_group(const QString &id, const QString &column, const QString &group,
                                           int index) {
    if (impl_->locked || !impl_->panels.contains(id) || !impl_->columns.contains(column) ||
        !impl_->group_state(impl_->columns.at(column), group))
        return false;
    auto &p = impl_->panels.at(id);
    const auto source = p.column;
    auto &old = impl_->columns.at(source);
    impl_->snapshot_sizes(old);
    impl_->group_state(old, p.group)->panels.removeAll(id);
    auto *target = impl_->group_state(impl_->columns.at(column), group);
    if (index < 0 || index > target->panels.size())
        index = target->panels.size();
    target->panels.insert(index, id);
    p.column = column;
    p.group = group;
    {
        QScopedValueRollback guard(impl_->applying, true);
        for (auto &[key, g] : old.groups)
            g.stack->removeWidget(p.dock);
        p.dock->hide();
    }
    impl_->render_column(source);
    impl_->schedule_prune();
    reveal_panel(id);
    return true;
}
bool SidebarWorkspace::split_panel(const QString &id, const QString &column, const QString &near,
                                   bool after) {
    if (impl_->locked || !impl_->columns.contains(column) || !impl_->panels.contains(id))
        return false;
    auto &c = impl_->columns.at(column);
    int index = 0;
    for (; index < c.state.groups.size(); ++index)
        if (c.state.groups[index].id == near)
            break;
    const auto group = impl_->new_group(c, index + (after ? 1 : 0)).id;
    return move_panel_to_group(id, column, group);
}
bool SidebarWorkspace::float_panel(const QString &id, QPoint point) {
    if (impl_->locked || !impl_->panels.contains(id))
        return false;
    QPointer<SidebarWorkspace> alive(this);
    const auto target = add_column(impl_->columns.at(panel_column(id)).state.side);
    if (!move_panel(id, target) || !alive)
        return false;
    if (panel_column(id) != target || !panel_open(id))
        return false;
    auto &c = impl_->columns.at(target);
    c.dock->setFloating(true);
    c.dock->resize(c.state.expanded_width, 500);
    c.dock->move(point - QPoint(30, 12));
    c.dock->show();
    fit_workspace_window(c.dock);
    return true;
}
void SidebarWorkspace::set_column_mode(const QString &id, SidebarMode mode) {
    if (!impl_->columns.contains(id))
        return;
    QPointer<SidebarWorkspace> alive(this);
    if (impl_->temporary)
        toggle_temporarily_hidden();
    if (!alive)
        return;
    auto &c = impl_->columns.at(id);
    impl_->snapshot_sizes(c);
    c.state.mode = mode;
    c.automatic_mode = -1;
    impl_->render_column(id);
    impl_->restore_sizes(c);
    const auto changed = presentation_changed;
    if (changed)
        changed();
}
void SidebarWorkspace::set_group_collapsed(const QString &column, const QString &group, bool collapsed) {
    if (!impl_->columns.contains(column))
        return;
    auto &c = impl_->columns.at(column);
    auto *state = impl_->group_state(c, group);
    if (!state)
        return;
    impl_->snapshot_sizes(c);
    state->collapsed = collapsed;
    impl_->render_column(column);
    impl_->restore_sizes(c);
    const auto callback = presentation_changed;
    if (callback)
        callback();
}
void SidebarWorkspace::toggle_single(const QString &id) {
    if (impl_->columns.contains(id))
        set_column_mode(id, impl_->effective(impl_->columns.at(id)) == SidebarMode::Expanded
                                ? SidebarMode::Icons
                                : SidebarMode::Expanded);
}
void SidebarWorkspace::toggle_double(const QString &id) {
    if (!impl_->columns.contains(id))
        return;
    if (impl_->temporary) {
        toggle_temporarily_hidden();
        return;
    }
    auto &column = impl_->columns.at(id);
    auto &s = column.state;
    const auto shown = impl_->effective(column);
    if (shown == SidebarMode::Collapsed)
        set_column_mode(id, s.mode == SidebarMode::Collapsed ? s.return_mode : s.mode);
    else {
        s.return_mode = shown;
        set_column_mode(id, SidebarMode::Collapsed);
    }
}
void SidebarWorkspace::resize_column(const QString &id, int width) {
    if (!impl_->columns.contains(id))
        return;
    auto &c = impl_->columns.at(id);
    impl_->snapshot_sizes(c);
    c.state.expanded_width = std::clamp(width, 96, 1600);
    impl_->restore_sizes(c);
}
void SidebarWorkspace::set_locked(bool value) {
    impl_->locked = value;
    if (value)
        impl_->cancel_drag();
    impl_->render_all();
}
bool SidebarWorkspace::locked() const { return impl_->locked; }
void SidebarWorkspace::toggle_temporarily_hidden() {
    if (!impl_->temporary)
        for (auto &[id, c] : impl_->columns)
            impl_->snapshot_sizes(c);
    impl_->temporary = !impl_->temporary;
    impl_->render_all();
    if (!impl_->temporary)
        for (auto &[id, c] : impl_->columns)
            impl_->restore_sizes(c);
    const auto changed = presentation_changed;
    if (changed)
        changed();
}
bool SidebarWorkspace::temporarily_hidden() const { return impl_->temporary; }
void SidebarWorkspace::set_panel_actions(const QString &id, const QList<QAction *> &actions) {
    if (impl_->panels.contains(id)) {
        auto &target = impl_->panels.at(id).actions;
        target.clear();
        for (auto *action : actions)
            target.append(QPointer<QAction>(action));
    }
}
void SidebarWorkspace::begin_panel_drag(const QString &id, QWidget *source) {
    if (impl_->locked || !impl_->panels.contains(id) || !source)
        return;
    ++impl_->drag_serial;
    impl_->dragging = id;
    impl_->drag_column = impl_->panels.at(id).column;
    impl_->drag_group = impl_->panels.at(id).group;
    impl_->drag_source = source;
    impl_->drag_panel = impl_->panels.at(id).dock;
}
bool SidebarWorkspace::eventFilter(QObject *object, QEvent *event) {
    if (object == impl_->window && event->type() == QEvent::Show && !impl_->sizes_ready)
        impl_->schedule_sizes();
    if (object == impl_->window && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
        impl_->schedule_adapt();
    if (!impl_->dragging.isEmpty()) {
        if (event->type() == QEvent::ApplicationDeactivate || event->type() == QEvent::UngrabMouse ||
            (event->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape))
            impl_->cancel_drag();
        else if (event->type() == QEvent::MouseButtonRelease &&
                 static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
            const auto id = impl_->dragging;
            const bool valid = impl_->drag_source && impl_->drag_source->isVisible() && impl_->drag_panel &&
                               impl_->panels.at(id).open &&
                               qApp->applicationState() == Qt::ApplicationActive &&
                               impl_->panels.at(id).column == impl_->drag_column &&
                               impl_->panels.at(id).group == impl_->drag_group && !impl_->locked &&
                               !QApplication::activeModalWidget() && !QApplication::activePopupWidget();
            const auto point = static_cast<QMouseEvent *>(event)->globalPosition().toPoint();
            const auto source = impl_->drag_source;
            const auto panel = impl_->drag_panel;
            const auto column = impl_->drag_column, group = impl_->drag_group;
            impl_->cancel_drag();
            const auto serial = impl_->drag_serial;
            if (valid)
                QTimer::singleShot(0, this, [this, id, source, panel, column, group, serial, point] {
                    if (serial != impl_->drag_serial || !source || !panel || !source->isVisible() ||
                        impl_->locked || qApp->applicationState() != Qt::ApplicationActive ||
                        QApplication::activeModalWidget() || QApplication::activePopupWidget() ||
                        !panel_open(id))
                        return;
                    const auto found = impl_->panels.find(id);
                    if (found == impl_->panels.end() || found->second.dock != panel ||
                        found->second.column != column || found->second.group != group)
                        return;
                    impl_->drop_panel(id, point);
                });
            // The source must finish QTabBar/native release and its implicit grab.
            return false;
        }
    }
    if (event->type() == QEvent::Show) {
        if (auto *dock = qobject_cast<QDockWidget *>(object); dock && dock->isWindow())
            watch_workspace_screen(dock);
    }
    if (!impl_->applying && event->type() == QEvent::Close) {
        for (const auto &[id, p] : impl_->panels)
            if (object == p.dock) {
                static_cast<QCloseEvent *>(event)->ignore();
                close_panel(id);
                return true;
            }
        for (const auto &[id, c] : impl_->columns)
            if (object == c.dock) {
                const auto members = c.state.panels;
                static_cast<QCloseEvent *>(event)->ignore();
                QPointer<SidebarWorkspace> alive(this);
                for (const auto &p : members) {
                    if (panel_column(p) == id)
                        close_panel(p);
                    if (!alive)
                        return true;
                }
                return true;
            }
    }
    return QObject::eventFilter(object, event);
}
void SidebarWorkspace::save(QSettings &settings) const {
    QStringList saved_order = impl_->order;
    std::stable_sort(saved_order.begin(), saved_order.end(), [this](const QString &a, const QString &b) {
        const auto &x = impl_->columns.at(a);
        const auto &y = impl_->columns.at(b);
        if (x.state.side != y.state.side)
            return int(x.state.side) < int(y.state.side);
        if (x.dock->isFloating() != y.dock->isFloating())
            return !x.dock->isFloating();
        return !x.dock->isFloating() && x.dock->mapToGlobal(QPoint{}).x() < y.dock->mapToGlobal(QPoint{}).x();
    });
    QJsonArray columns;
    for (const auto &id : saved_order) {
        auto &c = impl_->columns.at(id);
        if (c.state.panels.isEmpty())
            continue;
        impl_->snapshot_sizes(c);
        QJsonArray groups;
        for (const auto &g : c.state.groups) {
            if (g.panels.isEmpty())
                continue;
            QJsonArray members;
            for (const auto &p : g.panels)
                members.append(p);
            groups.append(QJsonObject{{"id", g.id},
                                      {"panels", members},
                                      {"active", g.active_panel},
                                      {"height", g.height},
                                      {"collapsed", g.collapsed}});
        }
        columns.append(QJsonObject{{"id", id},
                                   {"side", int(c.state.side)},
                                   {"groups", groups},
                                   {"active", c.state.active_panel},
                                   {"mode", int(c.state.mode)},
                                   {"returnMode", int(c.state.return_mode)},
                                   {"width", c.state.expanded_width},
                                   {"floating", c.dock->isFloating()},
                                   {"geometry", rectangle(c.dock->geometry())}});
    }
    QJsonObject open;
    for (const auto &[id, p] : impl_->panels)
        open.insert(id, p.open);
    settings.setValue("workspace/sidebar-layout",
                      QJsonDocument(QJsonObject{{"version", 2}, {"columns", columns}, {"open", open}})
                          .toJson(QJsonDocument::Compact));
}
void SidebarWorkspace::restore(QSettings &settings) {
    impl_->schedule_sizes();
    const auto saved =
        QJsonDocument::fromJson(settings.value("workspace/sidebar-layout").toByteArray()).object();
    if (saved.value("version").toInt() == 2) {
        for (auto &[id, c] : impl_->columns)
            for (auto &g : c.state.groups)
                g.panels.clear();
        std::set<QString> assigned, group_ids;
        QStringList order;
        for (const auto &entry : saved.value("columns").toArray()) {
            const auto o = entry.toObject();
            const auto id = o.value("id").toString();
            if (id.isEmpty() || order.contains(id))
                continue;
            const auto side = o.value("side").toInt() == int(Qt::RightDockWidgetArea)
                                  ? Qt::RightDockWidgetArea
                                  : Qt::LeftDockWidgetArea;
            impl_->create_column(id, side);
            auto &c = impl_->columns.at(id);
            c.state.side = side;
            impl_->align_grip(c);
            c.state.groups.clear();
            for (const auto &value : o.value("groups").toArray()) {
                const auto object = value.toObject();
                auto &g = impl_->new_group(c);
                const auto saved_group = object.value("id").toString();
                if (!saved_group.isEmpty() && group_ids.insert(saved_group).second)
                    g.id = saved_group;
                else
                    group_ids.insert(g.id);
                for (const auto &member : object.value("panels").toArray()) {
                    const auto p = member.toString();
                    if (impl_->panels.contains(p) && assigned.insert(p).second) {
                        g.panels.append(p);
                        impl_->panels.at(p).column = id;
                        impl_->panels.at(p).group = g.id;
                    }
                }
                g.active_panel = object.value("active").toString();
                g.height = std::clamp(object.value("height").toInt(240), 40, 4000);
                g.collapsed = object.value("collapsed").toBool();
            }
            c.state.active_panel = o.value("active").toString();
            c.state.mode = SidebarMode(std::clamp(o.value("mode").toInt(), 0, 2));
            c.state.return_mode = SidebarMode(std::clamp(o.value("returnMode").toInt(), 0, 1));
            c.state.expanded_width = std::clamp(o.value("width").toInt(220), 96, 1600);
            c.state.floating = o.value("floating").toBool();
            c.state.floating_geometry = rectangle(o.value("geometry"));
            order.append(id);
        }
        for (const auto &id : impl_->order)
            if (!order.contains(id))
                order.append(id);
        impl_->order = order;
        for (auto &[id, p] : impl_->panels)
            if (!assigned.contains(id)) {
                auto &g = impl_->new_group(impl_->columns.at(p.column));
                g.panels.append(id);
                g.active_panel = id;
                p.group = g.id;
            }
        const auto open = saved.value("open").toObject();
        for (auto &[id, p] : impl_->panels)
            if (open.contains(id))
                p.open = open.value(id).toBool();
    }
    QScopedValueRollback guard(impl_->applying, true);
    QDockWidget *left{}, *right{};
    // Logical order/side is sufficient to restore a layout: no native blob is
    // required, and temporary rail widths never become expanded widths.
    // Remove the old topology completely before inserting the first column.
    // Interleaving removal/insertion can retain nested layout groups from it.
    for (const auto &id : impl_->order)
        impl_->window->removeDockWidget(impl_->columns.at(id).dock);
    for (const auto &id : impl_->order) {
        auto &c = impl_->columns.at(id);
        impl_->window->addDockWidget(c.state.side, c.dock);
        auto *&previous = c.state.side == Qt::RightDockWidgetArea ? right : left;
        if (previous)
            impl_->window->splitDockWidget(previous, c.dock, Qt::Horizontal);
        previous = c.dock;
        impl_->render_column(id);
        if (c.state.floating) {
            c.dock->setFloating(true);
            if (c.state.floating_geometry.isValid())
                c.dock->setGeometry(c.state.floating_geometry);
            fit_workspace_window(c.dock);
        }
    }
    impl_->restore_all_sizes(true);
    impl_->schedule_prune();
}
} // namespace paintman
