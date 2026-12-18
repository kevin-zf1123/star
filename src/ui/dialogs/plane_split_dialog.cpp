#include "plane_split_dialog.hpp"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdint>
#include <stdexcept>

namespace paintman {
namespace {

constexpr int minimum_visible_rows = 7;
constexpr int maximum_rows = 255;

QColor qcolor(retas::Pixel value) {
    return QColor::fromRgba64(value.r, value.g, value.b, value.a);
}

retas::Pixel pixel(QColor value) {
    const auto rgba = value.rgba64();
    return {rgba.red(), rgba.green(), rgba.blue(), rgba.alpha()};
}

bool supported_target(retas::PlaneSplitTarget target) {
    switch (target) {
    case retas::PlaneSplitTarget::MaskCurrent:
    case retas::PlaneSplitTarget::MainLine:
    case retas::PlaneSplitTarget::Color:
        return true;
    }
    return false;
}

} // namespace

PlaneSplitDialog::PlaneSplitDialog(QWidget* parent)
    : QDialog(parent), settings_(retas::default_plane_split_settings()) {
    setWindowTitle("分离");
    setObjectName("plane-split-dialog");
    resize(560, 530);
    load();

    auto* root = new QVBoxLayout(this);
    auto* introduction = new QLabel(
        "登记需要分离的线色。单击色块登记当前绘图色，双击可精确编辑颜色。", this);
    introduction->setWordWrap(true);
    root->addWidget(introduction);

    table_ = new QTableWidget(this);
    table_->setObjectName("plane-split-colors");
    table_->setColumnCount(2);
    table_->setHorizontalHeaderLabels({"启用", "线色"});
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    root->addWidget(table_, 1);

    connect(table_, &QTableWidget::cellClicked, this, [this](int row, int column) {
        if (column == 1) capture_row_color(row);
    });
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int column) {
        if (column == 1) choose_row_color(row);
    });
    connect(table_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) {
        if (item->column() != 0 || item->row() < 0 ||
            item->row() >= static_cast<int>(settings_.colors.size()))
            return;
        auto& row = settings_.colors[static_cast<std::size_t>(item->row())];
        row.done = item->checkState() == Qt::Checked &&
                           retas::plane_split_color_can_enable(row.color)
            ? 1 : 0;
        if (!row.done && item->checkState() == Qt::Checked) {
            const QSignalBlocker blocker(table_);
            item->setCheckState(Qt::Unchecked);
        }
        persist();
    });

    auto* rows = new QHBoxLayout;
    auto add_button = [this](QHBoxLayout* layout, const QString& text, auto action) {
        auto* button = new QPushButton(text, this);
        layout->addWidget(button);
        connect(button, &QPushButton::clicked, this, action);
        return button;
    };
    add_button(rows, "添加", [this] {
        if (settings_.colors.size() >= maximum_rows) return;
        settings_.colors.emplace_back();
        refresh(static_cast<int>(settings_.colors.size()) - 1);
        persist();
    })->setObjectName("plane-split-add-color");
    add_button(rows, "删除", [this] {
        const int row = table_->currentRow();
        if (row < 0 || row >= static_cast<int>(settings_.colors.size()) ||
            settings_.colors.size() <= minimum_visible_rows)
            return;
        settings_.colors.erase(settings_.colors.begin() + row);
        refresh(std::min(row, static_cast<int>(settings_.colors.size()) - 1));
        persist();
    })->setObjectName("plane-split-delete-color");
    add_button(rows, "绘图色 → 线色", [this] { capture_row_color(table_->currentRow()); })
        ->setObjectName("plane-split-capture-color");
    rows->addStretch();
    root->addLayout(rows);

    auto* form = new QFormLayout;
    target_ = new QComboBox(this);
    target_->setObjectName("plane-split-target");
    target_->addItem("蒙版当前平面",
                     static_cast<quint32>(retas::PlaneSplitTarget::MaskCurrent));
    target_->addItem("送至主线平面",
                     static_cast<quint32>(retas::PlaneSplitTarget::MainLine));
    target_->addItem("送至彩色平面",
                     static_cast<quint32>(retas::PlaneSplitTarget::Color));
    form->addRow("处理方式", target_);

    other_colors_ = new QCheckBox("处理登记色以外的颜色", this);
    other_colors_->setObjectName("plane-split-other-colors");
    form->addRow(other_colors_);

    auto* mask_row = new QHBoxLayout;
    specify_color_enabled_ = new QCheckBox("替换为指定色", this);
    specify_color_enabled_->setObjectName("plane-split-mask-enabled");
    specify_color_ = new QPushButton(this);
    specify_color_->setObjectName("plane-split-mask-color");
    specify_color_->setFixedSize(88, 24);
    specify_color_->setToolTip("单击选择指定色；右键登记当前绘图色");
    specify_color_->setContextMenuPolicy(Qt::CustomContextMenu);
    mask_row->addWidget(specify_color_enabled_);
    mask_row->addWidget(specify_color_);
    mask_row->addStretch();
    form->addRow("蒙版", mask_row);
    root->addLayout(form);

    policy_ = new QLabel(this);
    policy_->setObjectName("plane-split-policy");
    policy_->setWordWrap(true);
    root->addWidget(policy_);

    connect(target_, &QComboBox::currentIndexChanged, this, [this] {
        settings_.target = static_cast<retas::PlaneSplitTarget>(
            target_->currentData().toUInt());
        refresh_policy();
        persist();
    });
    connect(other_colors_, &QCheckBox::toggled, this, [this](bool checked) {
        settings_.other_colors = checked ? 1 : 0;
        persist();
    });
    connect(specify_color_enabled_, &QCheckBox::toggled, this, [this](bool checked) {
        settings_.specify_color_enabled = checked ? 1 : 0;
        refresh_policy();
        persist();
    });
    connect(specify_color_, &QPushButton::clicked, this,
            [this] { choose_specify_color(); });
    connect(specify_color_, &QWidget::customContextMenuRequested, this,
            [this](const QPoint&) { capture_specify_color(); });

    auto* actions = new QHBoxLayout;
    actions->addStretch();
    add_button(actions, "应用到当前画稿", [this] {
        persist();
        if (apply) apply(false);
    })->setObjectName("split-current");
    add_button(actions, "应用到胶片序列", [this] {
        persist();
        if (apply) apply(true);
    })->setObjectName("split-all-sequence");
    add_button(actions, "关闭", [this] { hide(); });
    root->addLayout(actions);

    status_ = new QLabel("分离操作由画稿事务统一提交，可整体撤销。", this);
    status_->setObjectName("plane-split-status");
    status_->setWordWrap(true);
    root->addWidget(status_);

    refresh(0);
}

PlaneSplitDialog::~PlaneSplitDialog() {
    persist();
}

void PlaneSplitDialog::load() {
    QSettings storage;
    storage.beginGroup("BatchSplit");
    const int stored_count = storage.value("ListSize", minimum_visible_rows).toInt();
    const int count = std::clamp(stored_count, 0, maximum_rows);
    settings_.colors.resize(static_cast<std::size_t>(std::max(minimum_visible_rows, count)));
    for (int row = 0; row < count; ++row) {
        auto& value = settings_.colors[static_cast<std::size_t>(row)];
        value.color = retas::unpack_plane_split_pff_color(
            storage.value(QString("Color-%1").arg(row),
                          retas::pack_plane_split_pff_color(value.color)).toULongLong());
        value.done = storage.value(QString("Done-%1").arg(row), value.done).toInt();
    }
    settings_.specify_color = retas::unpack_plane_split_pff_color(
        storage.value("SpecifyColor",
                      retas::pack_plane_split_pff_color(settings_.specify_color))
            .toULongLong());
    settings_.specify_color_enabled =
        storage.value("fSpecifyColor", settings_.specify_color_enabled).toInt();
    const auto stored_target = static_cast<retas::PlaneSplitTarget>(
        storage.value("PlaneType", 0).toUInt());
    settings_.target = supported_target(stored_target)
        ? stored_target : retas::PlaneSplitTarget::MaskCurrent;
    settings_.other_colors = storage.value("OtherColor", settings_.other_colors).toInt();
}

void PlaneSplitDialog::persist() const {
    QSettings storage;
    storage.beginGroup("BatchSplit");
    if (!storage.contains("AddColumns")) storage.setValue("AddColumns", 1);
    if (!storage.contains("DelColumns")) storage.setValue("DelColumns", 1);
    storage.setValue("ListSize", static_cast<int>(settings_.colors.size()));
    for (int row = 0; row < static_cast<int>(settings_.colors.size()); ++row) {
        const auto& value = settings_.colors[static_cast<std::size_t>(row)];
        storage.setValue(QString("Color-%1").arg(row),
                         retas::pack_plane_split_pff_color(value.color));
        storage.setValue(QString("Done-%1").arg(row), value.done);
    }
    storage.setValue("SpecifyColor",
                     retas::pack_plane_split_pff_color(settings_.specify_color));
    storage.setValue("fSpecifyColor", settings_.specify_color_enabled);
    storage.setValue("PlaneType", static_cast<quint32>(settings_.target));
    storage.setValue("OtherColor", settings_.other_colors);
}

void PlaneSplitDialog::set_settings(retas::PlaneSplitSettings settings) {
    if (settings.colors.size() > maximum_rows)
        throw std::length_error("分离颜色不能超过 255 行");
    if (!supported_target(settings.target))
        throw std::invalid_argument("不支持的分离目标平面");
    settings.colors.resize(
        std::max<std::size_t>(minimum_visible_rows, settings.colors.size()));
    settings_ = std::move(settings);
    refresh(0);
    persist();
}

void PlaneSplitDialog::set_status(const QString& text) {
    status_->setText(text);
}

void PlaneSplitDialog::refresh(int selected) {
    const QSignalBlocker blocker(table_);
    table_->setRowCount(static_cast<int>(settings_.colors.size()));
    for (int row = 0; row < static_cast<int>(settings_.colors.size()); ++row) {
        const auto& value = settings_.colors[static_cast<std::size_t>(row)];
        auto* enabled = new QTableWidgetItem;
        enabled->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable |
                          Qt::ItemIsUserCheckable);
        enabled->setCheckState(value.done ? Qt::Checked : Qt::Unchecked);
        table_->setItem(row, 0, enabled);

        const auto color = qcolor(value.color);
        auto* swatch = new QTableWidgetItem(
            QString("%1   α %2%").arg(color.name().toUpper())
                .arg(value.color.a * 100.0 / 65535.0, 0, 'f', 0));
        swatch->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        swatch->setBackground(color);
        swatch->setForeground(color.lightnessF() > 0.5 ? Qt::black : Qt::white);
        swatch->setToolTip(QString("R %1 · G %2 · B %3 · A %4")
                               .arg(value.color.r).arg(value.color.g)
                               .arg(value.color.b).arg(value.color.a));
        table_->setItem(row, 1, swatch);
    }
    if (selected >= 0 && selected < static_cast<int>(settings_.colors.size()))
        table_->selectRow(selected);

    const int target_index = target_->findData(static_cast<quint32>(settings_.target));
    if (target_index >= 0) {
        const QSignalBlocker target_blocker(target_);
        target_->setCurrentIndex(target_index);
    }
    {
        const QSignalBlocker other_blocker(other_colors_);
        other_colors_->setChecked(settings_.other_colors != 0);
    }
    {
        const QSignalBlocker specify_blocker(specify_color_enabled_);
        specify_color_enabled_->setChecked(settings_.specify_color_enabled != 0);
    }
    const auto color = qcolor(settings_.specify_color);
    specify_color_->setStyleSheet(
        QString("background:%1; color:%2;")
            .arg(color.name(QColor::HexArgb),
                 color.lightnessF() > 0.5 ? "black" : "white"));
    specify_color_->setText(color.name().toUpper());
    refresh_policy();
}

void PlaneSplitDialog::refresh_policy() {
    const bool masking = settings_.target == retas::PlaneSplitTarget::MaskCurrent;
    specify_color_enabled_->setEnabled(masking);
    specify_color_->setEnabled(masking && settings_.specify_color_enabled != 0);
    if (masking) {
        policy_->setText(settings_.other_colors
            ? "保留登记色以外的像素并清除登记色；可把保留的非白像素统一替换为指定色。"
            : "保留登记色并清除其他像素；可把保留的非白像素统一替换为指定色。");
    } else if (settings_.target == retas::PlaneSplitTarget::MainLine) {
        policy_->setText("把符合条件的线色送至主线平面；普通单平面图像会建立彩色／主线双平面。");
    } else {
        policy_->setText("把符合条件的线色送至彩色平面；普通单平面图像会建立彩色／主线双平面。");
    }
}

void PlaneSplitDialog::choose_row_color(int row) {
    if (row < 0 || row >= static_cast<int>(settings_.colors.size())) return;
    auto& value = settings_.colors[static_cast<std::size_t>(row)];
    const auto chosen = QColorDialog::getColor(qcolor(value.color), this, "分离线色",
                                                QColorDialog::ShowAlphaChannel);
    if (!chosen.isValid()) return;
    value.color = pixel(chosen);
    value.done = retas::plane_split_color_can_enable(value.color) ? 1 : 0;
    refresh(row);
    persist();
}

void PlaneSplitDialog::capture_row_color(int row) {
    if (row < 0 || row >= static_cast<int>(settings_.colors.size()) || !current_color)
        return;
    auto& value = settings_.colors[static_cast<std::size_t>(row)];
    value.color = current_color();
    value.done = retas::plane_split_color_can_enable(value.color) ? 1 : 0;
    refresh(row);
    persist();
}

void PlaneSplitDialog::choose_specify_color() {
    auto chosen = QColorDialog::getColor(qcolor(settings_.specify_color), this,
                                         "指定蒙版色");
    if (!chosen.isValid()) return;
    chosen.setAlpha(255);
    settings_.specify_color = pixel(chosen);
    refresh(table_->currentRow());
    persist();
}

void PlaneSplitDialog::capture_specify_color() {
    if (!current_color) return;
    settings_.specify_color = current_color();
    settings_.specify_color.a = 65535;
    settings_.specify_color_enabled = 1;
    refresh(table_->currentRow());
    persist();
}

} // namespace paintman
