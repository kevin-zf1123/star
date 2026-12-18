#pragma once
#include <QLayout>
#include <QString>
#include <QStringList>
#include <QWidget>
#include <functional>
#include <span>

class QVBoxLayout;
namespace paintman {
// Presentation data for one selectable tool. `group` orders the palette into
// the stages of a paint job: 0 select, 1 view/move, 2 draw, 3 fill,
// 4 line correction, 5 geometry and text.
struct ToolPresentation {
    const char *tag;
    const char *name;
    const char *hint;
    int group;
};
std::span<const ToolPresentation> tool_presentations();
const ToolPresentation *tool_presentation(const QString &tag);

// Left-to-right wrapping layout for fixed-size tool buttons. The palette
// height follows the column width, so a narrow column becomes a tall strip
// and a wide column a short grid without scrolling.
class FlowLayout final : public QLayout {
    QList<QLayoutItem *> items_;
    int spacing_;
    int arrange(QRect rect, bool apply) const;

  public:
    explicit FlowLayout(QWidget *parent, int margin = 6, int spacing = 2);
    ~FlowLayout() override;
    void addItem(QLayoutItem *item) override { items_.append(item); }
    int count() const override { return int(items_.size()); }
    QLayoutItem *itemAt(int index) const override { return items_.value(index); }
    QLayoutItem *takeAt(int index) override;
    Qt::Orientations expandingDirections() const override { return {}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return arrange(QRect(0, 0, width, 0), false); }
    QSize minimumSize() const override;
    QSize sizeHint() const override;
    void setGeometry(const QRect &rect) override;
};

// Shown over the empty document area. Offers the commands that begin a paint
// session and the recent files, each one click away.
class StartPage final : public QWidget {
    QVBoxLayout *recent_{};

  public:
    explicit StartPage(QWidget *workspace);
    void set_recent_files(const QStringList &paths);
    std::function<void(const QString &)> command;
    std::function<void(const QString &)> open_path;

  protected:
    bool eventFilter(QObject *, QEvent *) override;
};
} // namespace paintman
