#include "workspace_chrome.hpp"
#include "icons.hpp"
#include <QEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <array>

namespace paintman {
namespace {
constexpr std::array<ToolPresentation, 37> kTools{{
    {"SLRC", "矩形／椭圆选择", "拖动建立矩形或椭圆选区", 0},
    {"SLLA", "套索选择", "手绘或多边形选区", 0},
    {"SLWD", "魔棒选择", "点击选择相连的同色区域", 0},
    {"SLTR", "描画选择", "用笔触涂出选区", 0},
    {"SLOB", "对象选择", "选择并移动参考线", 0},
    {"ZOOM", "缩放", "点击或框选缩放视图", 1},
    {"HAND", "手形", "拖动平移视图", 1},
    {"LYMV", "图层移动", "移动当前图层内容", 1},
    {"FRMV", "画框移动", "编辑原点或摄影画框的位置、缩放与角度", 1},
    {"VPMV", "消失点移动", "添加、移动或删除消失点", 1},
    {"TRNS", "变换", "缩放或旋转浮动选区", 1},
    {"LTMV", "灯箱移动", "对齐灯箱中的参考图像", 1},
    {"SPUI", "吸管", "从画稿、色见本或灯箱取色", 1},
    {"PEN ", "钢笔", "在矢量作画或修正图层上描线", 2},
    {"PNCL", "铅笔", "固定笔触描线", 2},
    {"BRSH", "笔刷", "带笔压的描线", 2},
    {"ABRS", "喷枪", "柔边喷涂", 2},
    {"ERAS", "橡皮", "擦除线条或颜色", 2},
    {"BKT ", "填充", "点击填充封闭区域", 3},
    {"CLFL", "闭合填充", "圈出范围后填充其中的封闭区域", 3},
    {"SPFL", "延伸填充", "拖过多个区域连续填充", 3},
    {"BFIL", "连续填充", "向批处理当前行记录位置和颜色", 3},
    {"GRAD", "渐变", "拖动建立渐变填充", 3},
    {"JINT", "接线", "连接断开的线条端点", 4},
    {"LSMT", "平滑线", "平滑指定范围内的矢量线", 4},
    {"LVOL", "线宽", "加粗或减细线条", 4},
    {"LPUS", "线抓", "拖动抓取范围内的矢量线", 4},
    {"LCOL", "线色", "改变线条颜色", 4},
    {"DUST", "除尘", "清除扫描杂点", 4},
    {"ABEF", "柔化效果", "逐点采样颜色后柔化边界", 4},
    {"BLUR", "模糊", "局部柔化", 4},
    {"LINE", "直线", "绘制直线", 5},
    {"CURV", "曲线", "绘制曲线", 5},
    {"PLLN", "折线／曲线", "逐点绘制折线或曲线", 5},
    {"SHAP", "形状", "绘制矩形、椭圆与多边形", 5},
    {"TEXT", "文本", "输入文字", 5},
    {"STMP", "印章", "盖印登记的图像", 5},
}};
} // namespace

std::span<const ToolPresentation> tool_presentations() { return kTools; }
const ToolPresentation *tool_presentation(const QString &tag) {
    for (const auto &tool : kTools)
        if (tag == QLatin1String(tool.tag))
            return &tool;
    return nullptr;
}

FlowLayout::FlowLayout(QWidget *parent, int margin, int spacing) : QLayout(parent), spacing_(spacing) {
    setContentsMargins(margin, margin, margin, margin);
}
FlowLayout::~FlowLayout() {
    while (auto *item = takeAt(0))
        delete item;
}
QLayoutItem *FlowLayout::takeAt(int index) {
    return index >= 0 && index < items_.size() ? items_.takeAt(index) : nullptr;
}
QSize FlowLayout::minimumSize() const {
    QSize size;
    for (const auto *item : items_)
        size = size.expandedTo(item->minimumSize());
    const auto margins = contentsMargins();
    return size + QSize(margins.left() + margins.right(), margins.top() + margins.bottom());
}
QSize FlowLayout::sizeHint() const {
    // Six buttons per row is the default presentation of the tool palette.
    QSize cell;
    for (const auto *item : items_)
        if (item->widget() && !item->widget()->property("flow-break").toBool())
            cell = cell.expandedTo(item->sizeHint());
    const auto margins = contentsMargins();
    const int width = margins.left() + margins.right() + 6 * cell.width() + 5 * spacing_;
    return {width, heightForWidth(width)};
}
void FlowLayout::setGeometry(const QRect &rect) {
    QLayout::setGeometry(rect);
    arrange(rect, true);
}
int FlowLayout::arrange(QRect rect, bool apply) const {
    const auto margins = contentsMargins();
    const auto area = rect.adjusted(margins.left(), margins.top(), -margins.right(), -margins.bottom());
    int x = area.x(), y = area.y(), row = 0;
    for (auto *item : items_) {
        const auto hint = item->sizeHint();
        // A break item is a full-width separator between tool groups.
        if (item->widget() && item->widget()->property("flow-break").toBool()) {
            if (x != area.x()) {
                y += row + spacing_;
                x = area.x();
                row = 0;
            }
            if (apply)
                item->setGeometry(QRect(area.x(), y + 2, qMax(0, area.width()), hint.height()));
            y += hint.height() + 4 + spacing_;
            continue;
        }
        if (x != area.x() && x + hint.width() > area.right() + 1) {
            y += row + spacing_;
            x = area.x();
            row = 0;
        }
        if (apply)
            item->setGeometry(QRect(QPoint(x, y), hint));
        x += hint.width() + spacing_;
        row = qMax(row, hint.height());
    }
    return y + row - rect.y() + margins.bottom();
}

StartPage::StartPage(QWidget *workspace) : QWidget(workspace) {
    setObjectName("start-page");
    setAttribute(Qt::WA_StyledBackground);
    auto *outer = new QHBoxLayout(this);
    outer->addStretch(1);
    auto *column = new QVBoxLayout;
    column->setSpacing(8);
    outer->addLayout(column);
    outer->addStretch(1);
    column->addStretch(2);
    auto *title = new QLabel("PaintMan", this);
    title->setObjectName("start-title");
    column->addWidget(title);
    auto *subtitle = new QLabel("打开一张画稿或一个胶片文件夹开始上色，也可以把文件直接拖入窗口。", this);
    subtitle->setObjectName("start-subtitle");
    column->addWidget(subtitle);
    column->addSpacing(12);
    auto *actions = new QHBoxLayout;
    actions->setSpacing(8);
    for (const auto &[id, icon, text] : {std::tuple{"OPEN_SEQUENCE", "open-sequence", "打开胶片文件夹…"},
                                        std::tuple{"FILE_OPEN_CEL", "open", "打开画稿／图像…"},
                                        std::tuple{"FILE_NEW_CEL", "new", "新建画稿…"},
                                        std::tuple{"FILE_OPEN_CHART", "chart", "打开色指定表…"}}) {
        auto *button = new QPushButton(themed_icon(icon), text, this);
        button->setObjectName("start-action");
        button->setProperty("command", QString(id));
        button->setIconSize({18, 18});
        button->setCursor(Qt::PointingHandCursor);
        connect(button, &QPushButton::clicked, this, [this, id = QString(id)] {
            if (command)
                command(id);
        });
        actions->addWidget(button);
    }
    column->addLayout(actions);
    column->addSpacing(16);
    auto *section = new QLabel("最近文件", this);
    section->setObjectName("start-section");
    column->addWidget(section);
    recent_ = new QVBoxLayout;
    recent_->setSpacing(0);
    column->addLayout(recent_);
    column->addStretch(3);
    workspace->installEventFilter(this);
    setGeometry(workspace->rect());
}
void StartPage::set_recent_files(const QStringList &paths) {
    while (auto *item = recent_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    if (paths.isEmpty()) {
        auto *none = new QLabel("还没有最近文件", this);
        none->setObjectName("start-subtitle");
        recent_->addWidget(none);
        return;
    }
    for (const auto &path : paths.mid(0, 8)) {
        const QFileInfo info(path);
        auto *button = new QPushButton(info.fileName() + "    " + info.absolutePath(), this);
        button->setObjectName("start-recent");
        button->setToolTip(path);
        button->setCursor(Qt::PointingHandCursor);
        connect(button, &QPushButton::clicked, this, [this, path] {
            if (open_path)
                open_path(path);
        });
        recent_->addWidget(button);
    }
}
bool StartPage::eventFilter(QObject *object, QEvent *event) {
    if (object == parentWidget() && event->type() == QEvent::Resize)
        setGeometry(parentWidget()->rect());
    return QWidget::eventFilter(object, event);
}
} // namespace paintman
