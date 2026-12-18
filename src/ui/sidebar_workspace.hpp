#pragma once
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QDockWidget>
#include <functional>
#include <memory>

class QMainWindow;
class QSettings;
class QAction;
namespace paintman {
enum class SidebarMode { Expanded, Icons, Collapsed };
struct SidebarGroupState {
    QString id;
    QStringList panels;
    QString active_panel;
    int height{240};
    bool collapsed{};
};
struct SidebarColumnState {
    QString id;
    Qt::DockWidgetArea side{Qt::LeftDockWidgetArea};
    QStringList panels;
    QString active_panel;
    QList<SidebarGroupState> groups;
    SidebarMode mode{SidebarMode::Expanded};
    SidebarMode return_mode{SidebarMode::Expanded};
    int expanded_width{220};
    bool floating{};
    QRect floating_geometry;
};

// Owns logical membership/open state separately from QWidget visibility.
// Columns are real QDockWidgets; the original panel/content objects are moved
// between their tab stacks without being recreated.
class SidebarWorkspace final : public QObject {
  public:
    explicit SidebarWorkspace(QMainWindow *window);
    ~SidebarWorkspace() override;
    void register_panel(QString id, QDockWidget *panel, bool open, QString default_column,
                        Qt::DockWidgetArea side, int default_height = 240);
    void restore(QSettings &settings);
    void save(QSettings &settings) const;
    QStringList column_ids() const;
    SidebarColumnState column_state(const QString &id) const;
    QDockWidget *column_widget(const QString &id) const;
    QString panel_column(const QString &panel) const;
    bool panel_open(const QString &panel) const;
    bool panel_presented(const QString &panel) const;
    void reveal_panel(const QString &panel);
    void close_panel(const QString &panel);
    QString add_column(Qt::DockWidgetArea side, int index = -1);
    bool move_panel(const QString &panel, const QString &column, int index = -1);
    bool move_panel_to_group(const QString &panel, const QString &column, const QString &group,
                             int index = -1);
    bool split_panel(const QString &panel, const QString &column, const QString &near_group, bool after);
    bool float_panel(const QString &panel, QPoint position);
    void set_column_mode(const QString &column, SidebarMode mode);
    void set_group_collapsed(const QString &column, const QString &group, bool collapsed);
    void toggle_single(const QString &column);
    void toggle_double(const QString &column);
    void resize_column(const QString &column, int width);
    void set_locked(bool locked);
    bool locked() const;
    void toggle_temporarily_hidden();
    bool temporarily_hidden() const;
    void set_panel_actions(const QString &panel, const QList<QAction *> &actions);
    void begin_panel_drag(const QString &panel, QWidget *source);
    std::function<void()> presentation_changed;
    std::function<void(const QString &)> panel_activated;
    std::function<void(const QString &, bool)> panel_open_changed;

  protected:
    bool eventFilter(QObject *, QEvent *) override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace paintman
