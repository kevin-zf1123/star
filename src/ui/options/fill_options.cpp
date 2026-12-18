#include "fill_options.hpp"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include "../preference_settings.hpp"
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <limits>

namespace paintman {
namespace {

qulonglong pack(retas::Pixel pixel) {
    return (qulonglong(pixel.a) << 48) | (qulonglong(pixel.r) << 32) |
           (qulonglong(pixel.g) << 16) | pixel.b;
}

retas::Pixel unpack(qulonglong value) {
    return {std::uint16_t(value >> 32), std::uint16_t(value >> 16),
            std::uint16_t(value), std::uint16_t(value >> 48)};
}

QColor qcolor(retas::Pixel pixel) {
    return QColor::fromRgba64(pixel.r, pixel.g, pixel.b, pixel.a);
}

retas::Pixel pixel(QColor color) {
    const auto rgba = color.rgba64();
    return {rgba.red(), rgba.green(), rgba.blue(), rgba.alpha()};
}

QString indexed(const char* name, int bank) {
    return QString::fromLatin1(name) + '-' + QString::number(bank);
}

QString indexed_color(const char* name, int color, int bank) {
    return QString::fromLatin1(name) + QString::number(color) + '-' +
           QString::number(bank);
}

QString plain_color(const char* name, int color) {
    return QString::fromLatin1(name) + QString::number(color);
}

std::int32_t stored_int(const PreferenceSettings& settings,
                        const QString& key,
                        std::int32_t fallback) {
    const auto value = settings.value(key, fallback).toLongLong();
    return static_cast<std::int32_t>(std::clamp<qlonglong>(
        value, std::numeric_limits<std::int32_t>::min(),
        std::numeric_limits<std::int32_t>::max()));
}

bool load_include(PreferenceSettings& settings,
                  retas::IncludeFillSettings& include,
                  int bank) {
    const bool indexed_keys = settings.contains(indexed("IncludeFill", bank));
    if (!indexed_keys && !settings.contains("IncludeFill")) return false;
    const auto key = [&](const char* name) {
        return indexed_keys ? indexed(name, bank) : QString::fromLatin1(name);
    };
    include.mode = static_cast<retas::IncludeFillMode>(
        stored_int(settings, key("IncludeFill"),
                   static_cast<std::int32_t>(include.mode)));
    include.whole_vector = stored_int(settings, key("WholeVector"),
                                      include.whole_vector);
    for (int color_index = 0; color_index < 6; ++color_index) {
        const auto color_key = indexed_keys
            ? indexed_color("IncludeColor", color_index, bank)
            : plain_color("IncludeColor", color_index);
        include.enabled[color_index] = stored_int(
            settings, color_key, include.enabled[color_index]);
    }
    for (int custom = 0; custom < 3; ++custom) {
        const int legacy_index = custom + 3;
        const auto color_key = indexed_keys
            ? indexed_color("CustomColor", legacy_index, bank)
            : plain_color("CustomColor", legacy_index);
        include.custom_colors[custom] = unpack(settings.value(
            color_key, pack(include.custom_colors[custom])).toULongLong());
    }
    return true;
}

void save_include(PreferenceSettings& settings,
                  const retas::IncludeFillSettings& include,
                  int bank,
                  bool indexed_keys) {
    const auto key = [&](const char* name) {
        return indexed_keys ? indexed(name, bank) : QString::fromLatin1(name);
    };
    settings.setValue(key("IncludeFill"), static_cast<std::int32_t>(include.mode));
    settings.setValue(key("WholeVector"), include.whole_vector);
    for (int color_index = 0; color_index < 6; ++color_index) {
        settings.setValue(indexed_keys
                              ? indexed_color("IncludeColor", color_index, bank)
                              : plain_color("IncludeColor", color_index),
                          include.enabled[color_index]);
    }
    for (int custom = 0; custom < 3; ++custom) {
        const int legacy_index = custom + 3;
        settings.setValue(indexed_keys
                              ? indexed_color("CustomColor", legacy_index, bank)
                              : plain_color("CustomColor", legacy_index),
                          pack(include.custom_colors[custom]));
    }
}

} // namespace

FillOptions::FillOptions(QWidget* parent) : QWidget(parent) {
    setObjectName("fill-options");
    load();

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    auto* form = new QFormLayout;
    common_form_ = form;
    bank_ = new QComboBox(this);
    bank_->setObjectName("fill-current-set");
    bank_->addItems({"设置 1", "设置 2"});
    form->addRow("参数组", bank_);
    units_ = new QComboBox(this);
    units_->setObjectName("fill-tool-units");
    units_->addItem("像素", 0);
    units_->addItem("毫米", 1);
    form->addRow("工具单位", units_);
    include_mode_ = new QComboBox(this);
    include_mode_->setObjectName("include-fill-mode");
    include_mode_->addItem("无", static_cast<int>(retas::IncludeFillMode::None));
    include_mode_->addItem("指定色", static_cast<int>(retas::IncludeFillMode::SpecifiedColors));
    include_mode_->addItem("指定色以外", static_cast<int>(retas::IncludeFillMode::ExceptSpecifiedColors));
    form->addRow("吞色线", include_mode_);
    whole_vector_ = new QCheckBox("填充整条矢量线", this);
    whole_vector_->setObjectName("include-fill-whole-vector");
    form->addRow(whole_vector_);
    root->addLayout(form);

    auto* colors = new QGroupBox("吞色线颜色", this);
    include_colors_group_ = colors;
    auto* color_grid = new QGridLayout(colors);
    for (int index = 0; index < 6; ++index) {
        include_enabled_[index] = new QCheckBox(QString::number(index + 1), colors);
        include_enabled_[index]->setAccessibleName(QString("启用吞色线颜色 %1").arg(index + 1));
        include_enabled_[index]->setObjectName(QString("include-fill-color-%1").arg(index));
        include_colors_[index] = new QPushButton(colors);
        include_colors_[index]->setObjectName(QString("include-fill-swatch-%1").arg(index));
        include_colors_[index]->setFixedSize(42, 22);
        include_colors_[index]->setAccessibleName(QString("编辑吞色线颜色 %1").arg(index + 1));
        color_grid->addWidget(include_enabled_[index], index / 3, (index % 3) * 2);
        color_grid->addWidget(include_colors_[index], index / 3, (index % 3) * 2 + 1);
        connect(include_enabled_[index], &QCheckBox::toggled, this, [this, index](bool checked) {
            active_include().enabled[index] = checked ? 1 : 0;
            notify_changed();
        });
        include_colors_[index]->setToolTip("单击选择颜色；右键登记当前绘图色");
        connect(include_colors_[index], &QPushButton::clicked, this,
                [this, index] { choose_custom_color(index); });
        include_colors_[index]->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(include_colors_[index], &QWidget::customContextMenuRequested, this,
                [this, index](const QPoint&) { register_foreground(index); });
    }
    root->addWidget(colors);

    auto* behavior = new QGroupBox("边界与参照", this);
    bucket_group_ = behavior;
    behavior->setObjectName("bucket-fill-controls");
    auto* behavior_form = new QFormLayout(behavior);
    close_gap_ = new QCheckBox("补缝", behavior);
    close_gap_->setObjectName("fill-close-gap-on");
    behavior_form->addRow(close_gap_);
    close_gap_px_ = new QSpinBox(behavior);
    close_gap_px_->setObjectName("fill-close-gap-px");
    close_gap_px_->setRange(0, 200);
    close_gap_px_->setSuffix(" px");
    behavior_form->addRow("补缝距离", close_gap_px_);
    close_gap_mm_ = new QDoubleSpinBox(behavior);
    close_gap_mm_->setObjectName("fill-close-gap-mm");
    close_gap_mm_->setRange(0.0, 20.0);
    close_gap_mm_->setDecimals(2);
    close_gap_mm_->setSingleStep(0.1);
    close_gap_mm_->setSuffix(" mm");
    behavior_form->addRow("物理距离", close_gap_mm_);
    color_margin_ = new QSpinBox(behavior);
    color_margin_->setObjectName("fill-color-margin");
    color_margin_->setRange(0, 255);
    behavior_form->addRow("颜色容差", color_margin_);
    use_light_line_ = new QCheckBox("参照灯箱线", behavior);
    use_light_line_->setObjectName("fill-use-light-line");
    behavior_form->addRow(use_light_line_);
    use_light_color_ = new QCheckBox("参照灯箱颜色", behavior);
    use_light_color_->setObjectName("fill-use-light-color");
    behavior_form->addRow(use_light_color_);
    stop_if_leaked_ = new QCheckBox("漏色停止", behavior);
    stop_if_leaked_->setObjectName("fill-stop-if-leaked");
    behavior_form->addRow(stop_if_leaked_);
    fill_separated_ = new QCheckBox("分离填充", behavior);
    fill_separated_->setObjectName("fill-separated");
    behavior_form->addRow(fill_separated_);
    root->addWidget(behavior);

    auto* close = new QGroupBox("闭合填充（O）", this);
    close_group_ = close;
    close->setObjectName("close-fill-controls");
    auto* close_form = new QFormLayout(close);
    close_pen_type_ = new QComboBox(close);
    close_pen_type_->setObjectName("close-fill-pen-type");
    close_pen_type_->addItem("自由笔", 0);
    close_pen_type_->addItem("矩形范围", 1);
    close_pen_type_->addItem("多点范围", 2);
    close_pen_type_->addItem("套索范围", 3);
    close_form->addRow("范围", close_pen_type_);
    close_width_px_ = new QSpinBox(close);
    close_width_px_->setObjectName("close-fill-width-px");
    close_width_px_->setRange(1, 200);
    close_width_px_->setSuffix(" px");
    close_form->addRow("线宽", close_width_px_);
    close_width_mm_ = new QDoubleSpinBox(close);
    close_width_mm_->setObjectName("close-fill-width-mm");
    close_width_mm_->setRange(0.1, 20.0);
    close_width_mm_->setDecimals(1);
    close_width_mm_->setSingleStep(0.1);
    close_width_mm_->setSuffix(" mm");
    close_form->addRow("物理线宽", close_width_mm_);
    close_pressure_ = new QCheckBox("笔压控制线宽", close);
    close_pressure_->setObjectName("close-fill-pressure");
    close_form->addRow(close_pressure_);
    close_sync_ = new QCheckBox("线宽随视图倍率同步", close);
    close_sync_->setObjectName("close-fill-sync-view-scale");
    close_form->addRow(close_sync_);
    close_transparent_ = new QCheckBox("仅填充透明部分", close);
    close_transparent_->setObjectName("close-fill-only-transparent");
    close_form->addRow(close_transparent_);
    root->addWidget(close);
    connect(close_pen_type_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0) return;
        settings_.close_fill.pen_type = close_pen_type_->itemData(index).toInt();
        refresh_controls();notify_changed();
    });
    connect(close_width_px_, &QSpinBox::valueChanged, this, [this](int value) {
        settings_.close_fill.pen_width_px = value;notify_changed();
    });
    connect(close_width_mm_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        settings_.close_fill.pen_width_mm = value;notify_changed();
    });
    connect(close_pressure_, &QCheckBox::toggled, this, [this](bool checked) {
        settings_.close_fill.pressure_on = checked ? 1 : 0;notify_changed();
    });
    connect(close_sync_, &QCheckBox::toggled, this, [this](bool checked) {
        settings_.close_fill.sync_view_scale = checked ? 1 : 0;notify_changed();
    });
    connect(close_transparent_, &QCheckBox::toggled, this, [this](bool checked) {
        settings_.close_fill.only_transparent = checked ? 1 : 0;notify_changed();
    });

    auto* spread = new QGroupBox("延伸填充（U）", this);
    spread_group_ = spread;
    spread->setObjectName("spread-fill-controls");
    auto* spread_form = new QFormLayout(spread);
    spread_width_px_ = new QSpinBox(spread);
    spread_width_px_->setObjectName("spread-fill-width-px");
    spread_width_px_->setRange(1, 200);
    spread_width_px_->setSuffix(" px");
    spread_form->addRow("线宽", spread_width_px_);
    spread_width_mm_ = new QDoubleSpinBox(spread);
    spread_width_mm_->setObjectName("spread-fill-width-mm");
    spread_width_mm_->setRange(0.1, 20.0);
    spread_width_mm_->setDecimals(1);
    spread_width_mm_->setSingleStep(0.1);
    spread_width_mm_->setSuffix(" mm");
    spread_form->addRow("物理线宽", spread_width_mm_);
    spread_effect_ = new QComboBox(spread);
    spread_effect_->setObjectName("spread-fill-effect");
    spread_effect_->addItem("弱", 1);
    spread_effect_->addItem("中", 2);
    spread_effect_->addItem("强", 3);
    spread_form->addRow("效果", spread_effect_);
    spread_fixed_anchor_ = new QCheckBox("固定下笔起点", spread);
    spread_fixed_anchor_->setObjectName("spread-fill-fixed-anchor");
    spread_fixed_anchor_->setToolTip(
        "启用时每次移动都从最初下笔点延伸；关闭时从上一个采样点继续。");
    spread_form->addRow(spread_fixed_anchor_);
    root->addWidget(spread);

    policy_note_ = new QLabel(this);
    policy_note_->setObjectName("include-fill-policy-note");
    policy_note_->setWordWrap(true);
    root->addWidget(policy_note_);
    root->addStretch();

    connect(bank_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0) return;
        settings_.current_set = index;
        refresh_controls();
        notify_changed();
    });
    connect(units_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0) return;
        settings_.use_mm_for_tools = units_->itemData(index).toInt();
        refresh_controls();
        notify_changed();
    });
    connect(include_mode_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0) return;
        active_include().mode = static_cast<retas::IncludeFillMode>(
            include_mode_->itemData(index).toInt());
        refresh_controls();
        notify_changed();
    });
    connect(whole_vector_, &QCheckBox::toggled, this, [this](bool checked) {
        active_include().whole_vector = checked ? 1 : 0;
        notify_changed();
    });
    connect(close_gap_, &QCheckBox::toggled, this, [this](bool checked) {
        settings_.active_bucket().close_gap_on = checked ? 1 : 0;
        refresh_controls();
        notify_changed();
    });
    connect(close_gap_px_, &QSpinBox::valueChanged, this, [this](int value) {
        settings_.active_bucket().close_gap_distance_px = value;
        notify_changed();
    });
    connect(close_gap_mm_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        settings_.active_bucket().close_gap_distance_mm = value;
        notify_changed();
    });
    connect(color_margin_, &QSpinBox::valueChanged, this, [this](int value) {
        settings_.active_bucket().color_margin = value;
        notify_changed();
    });
    connect(use_light_line_, &QCheckBox::toggled, this, [this](bool checked) {
        settings_.active_bucket().use_light_line = checked ? 1 : 0;
        notify_changed();
    });
    connect(use_light_color_, &QCheckBox::toggled, this, [this](bool checked) {
        settings_.active_bucket().use_light_color = checked ? 1 : 0;
        notify_changed();
    });
    connect(stop_if_leaked_, &QCheckBox::toggled, this, [this](bool checked) {
        settings_.active_bucket().stop_if_leaked = checked ? 1 : 0;
        notify_changed();
    });
    connect(fill_separated_, &QCheckBox::toggled, this, [this](bool checked) {
        settings_.active_bucket().fill_separated = checked ? 1 : 0;
        refresh_controls();
        notify_changed();
    });
    connect(spread_width_px_, &QSpinBox::valueChanged, this, [this](int value) {
        settings_.spread_fill.pen_width_px = value;
        notify_changed();
    });
    connect(spread_width_mm_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        settings_.spread_fill.pen_width_mm = value;
        notify_changed();
    });
    connect(spread_effect_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0) return;
        settings_.spread_fill.effect_choice = spread_effect_->itemData(index).toInt();
        notify_changed();
    });
    connect(spread_fixed_anchor_, &QCheckBox::toggled, this, [this](bool checked) {
        settings_.spread_fill.drag_closed_area = checked ? 1 : 0;
        notify_changed();
    });

    refresh_controls();
}

FillOptions::~FillOptions() {
    persist();
}

void FillOptions::load() {
    PreferenceSettings settings;
    settings_.use_mm_for_tools = stored_int(
        settings, "PrefInfo/UseMmForTool", settings_.use_mm_for_tools);
    settings_.undo_time_seconds = settings.value("PrefInfo/UndoTime", settings_.undo_time_seconds).toDouble();
    settings.beginGroup("BucketTool");
    settings_.current_set = std::clamp(stored_int(settings, "CurrentSet", 0), 0, 1);
    for (int bank = 0; bank < 2; ++bank) {
        auto& value = settings_.bucket_banks[bank];
        if (!load_include(settings, value.include, bank))
            value.include.custom_colors[0] = retas::Pixel::rgba8(255, 0, 255);
        const bool indexed_bucket = settings.contains(indexed("CloseGapOn", bank));
        const bool legacy_bucket = settings.contains("CloseGapOn");
        if (!indexed_bucket && !legacy_bucket) continue;
        const auto key = [&](const char* name) {
            return indexed_bucket ? indexed(name, bank) : QString::fromLatin1(name);
        };
        value.close_gap_on = stored_int(settings, key("CloseGapOn"), value.close_gap_on);
        value.close_gap_distance_mm = settings.value(
            key("CloseGapDistMm"), value.close_gap_distance_mm).toDouble();
        value.close_gap_distance_px = stored_int(
            settings, key("CloseGapDistPx"), value.close_gap_distance_px);
        value.color_margin = stored_int(settings, key("ColorMargin"), value.color_margin);
        value.use_light_line = stored_int(settings, key("UseLightLine"), value.use_light_line);
        value.use_light_color = stored_int(settings, key("UseLightColor"), value.use_light_color);
        value.stop_if_leaked = stored_int(settings, key("StopIfLeaked"), value.stop_if_leaked);
        value.fill_separated = indexed_bucket
            ? stored_int(settings, indexed("FillSeparated", bank), value.fill_separated)
            : 0;
    }
    settings.endGroup();

    settings.beginGroup("CloseFillTool");
    if (!load_include(settings, settings_.close_fill.include, 0))
        settings_.close_fill.include.custom_colors[0] = retas::Pixel::rgba8(255, 0, 255);
    settings_.close_fill.pen_type = stored_int(settings, "PenType", settings_.close_fill.pen_type);
    settings_.close_fill.pen_width_mm = settings.value(
        "PenWidthMm", settings_.close_fill.pen_width_mm).toDouble();
    settings_.close_fill.pen_width_px = stored_int(
        settings, "PenWidthPx", settings_.close_fill.pen_width_px);
    settings_.close_fill.pressure_on = stored_int(
        settings, "PressureOn", settings_.close_fill.pressure_on);
    settings_.close_fill.sync_view_scale = stored_int(
        settings, "SyncViewScale", settings_.close_fill.sync_view_scale);
    settings_.close_fill.only_transparent = stored_int(
        settings, "OnlyTransparent", settings_.close_fill.only_transparent);
    settings.endGroup();

    settings.beginGroup("SpreadFillTool");
    settings_.spread_fill.pen_width_mm = settings.value(
        "PenWidthMm", settings_.spread_fill.pen_width_mm).toDouble();
    settings_.spread_fill.pen_width_px = stored_int(
        settings, "PenWidthPx", settings_.spread_fill.pen_width_px);
    settings_.spread_fill.effect_choice = stored_int(
        settings, "EffectChoice", settings_.spread_fill.effect_choice);
    settings_.spread_fill.drag_closed_area = stored_int(
        settings, "DragClosedArea", settings_.spread_fill.drag_closed_area);
    settings.endGroup();

    // User extension lives outside the original provider groups. Legacy
    // profiles retain their B/G/R constants unless explicitly overridden.
    settings.beginGroup("PaintManRebuild/IncludeFillColors");
    const auto read_primary = [&](retas::IncludeFillSettings& include, const QString& provider) {
        for (int slot = 0; slot < 3; ++slot)
            include.primary_colors[slot] = unpack(settings.value(
                provider + '/' + QString::number(slot), pack(include.primary_colors[slot])).toULongLong());
    };
    for (int bank = 0; bank < 2; ++bank)
        read_primary(settings_.bucket_banks[bank].include, QString("Bucket%1").arg(bank));
    read_primary(settings_.close_fill.include, "Close");
    settings.endGroup();
}

void FillOptions::persist() const {
    PreferenceSettings settings;
    settings.setValue("PrefInfo/UseMmForTool", settings_.use_mm_for_tools);
    settings.setValue("PrefInfo/UndoTime", settings_.undo_time_seconds);
    settings.beginGroup("BucketTool");
    settings.setValue("CurrentSet", settings_.current_set);
    for (int bank = 0; bank < 2; ++bank) {
        const auto& value = settings_.bucket_banks[bank];
        save_include(settings, value.include, bank, true);
        settings.setValue(indexed("CloseGapOn", bank), value.close_gap_on);
        settings.setValue(indexed("CloseGapDistMm", bank), value.close_gap_distance_mm);
        settings.setValue(indexed("CloseGapDistPx", bank), value.close_gap_distance_px);
        settings.setValue(indexed("ColorMargin", bank), value.color_margin);
        settings.setValue(indexed("UseLightLine", bank), value.use_light_line);
        settings.setValue(indexed("UseLightColor", bank), value.use_light_color);
        settings.setValue(indexed("StopIfLeaked", bank), value.stop_if_leaked);
        settings.setValue(indexed("FillSeparated", bank), value.fill_separated);
    }
    settings.endGroup();

    settings.beginGroup("CloseFillTool");
    save_include(settings, settings_.close_fill.include, 0, true);
    settings.setValue("PenType", settings_.close_fill.pen_type);
    settings.setValue("PenWidthMm", settings_.close_fill.pen_width_mm);
    settings.setValue("PenWidthPx", settings_.close_fill.pen_width_px);
    settings.setValue("PressureOn", settings_.close_fill.pressure_on);
    settings.setValue("SyncViewScale", settings_.close_fill.sync_view_scale);
    settings.setValue("OnlyTransparent", settings_.close_fill.only_transparent);
    settings.endGroup();

    settings.beginGroup("SpreadFillTool");
    settings.setValue("PenWidthMm", settings_.spread_fill.pen_width_mm);
    settings.setValue("PenWidthPx", settings_.spread_fill.pen_width_px);
    settings.setValue("EffectChoice", settings_.spread_fill.effect_choice);
    settings.setValue("DragClosedArea", settings_.spread_fill.drag_closed_area);
    settings.endGroup();
    settings.beginGroup("PaintManRebuild/IncludeFillColors");
    const auto write_primary = [&](const retas::IncludeFillSettings& include, const QString& provider) {
        for (int slot = 0; slot < 3; ++slot)
            settings.setValue(provider + '/' + QString::number(slot), pack(include.primary_colors[slot]));
    };
    for (int bank = 0; bank < 2; ++bank)
        write_primary(settings_.bucket_banks[bank].include, QString("Bucket%1").arg(bank));
    write_primary(settings_.close_fill.include, "Close");
    settings.endGroup();
    settings.sync();
}

void FillOptions::refresh_controls() {
    const auto& value = settings_.active_bucket();
    const auto& include = active_include();
    const bool bucket = active_tool_ == "BKT ";
    const bool close = active_tool_ == "CLFL";
    const bool spread = active_tool_ == "SPFL";
    const bool separated = bucket && value.fill_separated;
    common_form_->setRowVisible(bank_, bucket);
    common_form_->setRowVisible(include_mode_, !spread);
    common_form_->setRowVisible(whole_vector_, !spread);
    include_colors_group_->setVisible(!spread);
    bucket_group_->setVisible(bucket);
    close_group_->setVisible(close);
    spread_group_->setVisible(spread);
    const QSignalBlocker bank_block(bank_);
    const QSignalBlocker units_block(units_);
    const QSignalBlocker mode_block(include_mode_);
    const QSignalBlocker whole_block(whole_vector_);
    const QSignalBlocker close_block(close_gap_);
    const QSignalBlocker gap_mm_block(close_gap_mm_);
    const QSignalBlocker gap_px_block(close_gap_px_);
    const QSignalBlocker margin_block(color_margin_);
    const QSignalBlocker light_line_block(use_light_line_);
    const QSignalBlocker light_color_block(use_light_color_);
    const QSignalBlocker leak_block(stop_if_leaked_);
    const QSignalBlocker separated_block(fill_separated_);
    const QSignalBlocker spread_mm_block(spread_width_mm_);
    const QSignalBlocker spread_px_block(spread_width_px_);
    const QSignalBlocker spread_effect_block(spread_effect_);
    const QSignalBlocker spread_anchor_block(spread_fixed_anchor_);
    const QSignalBlocker close_type_block(close_pen_type_);
    const QSignalBlocker close_mm_block(close_width_mm_);
    const QSignalBlocker close_px_block(close_width_px_);
    const QSignalBlocker close_pressure_block(close_pressure_);
    const QSignalBlocker close_sync_block(close_sync_);
    const QSignalBlocker close_transparent_block(close_transparent_);
    const int expected_modes = close ? 2 : 3;
    if (include_mode_->count() != expected_modes) {
        include_mode_->clear();
        include_mode_->addItem("无", 0);include_mode_->addItem("指定色", 1);
        if (!close) include_mode_->addItem("指定色以外", 2);
    }
    close_pen_type_->setCurrentIndex(close_pen_type_->findData(settings_.close_fill.pen_type));
    close_width_mm_->setValue(settings_.close_fill.pen_width_mm);
    close_width_px_->setValue(settings_.close_fill.pen_width_px);
    close_pressure_->setChecked(settings_.close_fill.pressure_on != 0);
    close_sync_->setChecked(settings_.close_fill.sync_view_scale != 0);
    close_transparent_->setChecked(settings_.close_fill.only_transparent != 0);
    bank_->setCurrentIndex(std::clamp(settings_.current_set, 0, 1));
    units_->setCurrentIndex(settings_.use_mm_for_tools != 0 ? 1 : 0);
    const int mode = include_mode_->findData(static_cast<int>(include.mode));
    include_mode_->setCurrentIndex(mode);
    whole_vector_->setChecked(include.whole_vector != 0);
    close_gap_->setChecked(value.close_gap_on != 0);
    close_gap_mm_->setValue(value.close_gap_distance_mm);
    close_gap_px_->setValue(value.close_gap_distance_px);
    color_margin_->setValue(value.color_margin);
    use_light_line_->setChecked(value.use_light_line != 0);
    use_light_color_->setChecked(value.use_light_color != 0);
    stop_if_leaked_->setChecked(value.stop_if_leaked != 0);
    fill_separated_->setChecked(value.fill_separated != 0);
    spread_width_mm_->setValue(settings_.spread_fill.pen_width_mm);
    spread_width_px_->setValue(settings_.spread_fill.pen_width_px);
    spread_effect_->setCurrentIndex(
        spread_effect_->findData(settings_.spread_fill.effect_choice));
    spread_fixed_anchor_->setChecked(settings_.spread_fill.drag_closed_area != 0);
    for (int index = 0; index < 6; ++index) {
        const QSignalBlocker blocker(include_enabled_[index]);
        include_enabled_[index]->setChecked(include.enabled[index] != 0);
        include_enabled_[index]->setEnabled(include.mode != retas::IncludeFillMode::None &&
                                             !separated);
    }
    whole_vector_->setEnabled(bucket && include.mode == retas::IncludeFillMode::SpecifiedColors &&
                              !separated);
    const bool metric = settings_.use_mm_for_tools != 0;
    close_gap_px_->setEnabled(value.close_gap_on != 0 && !separated && !metric);
    close_gap_mm_->setEnabled(value.close_gap_on != 0 && !separated && metric);
    close_width_px_->setEnabled(!metric);
    close_width_mm_->setEnabled(metric);
    spread_width_px_->setEnabled(!metric);
    spread_width_mm_->setEnabled(metric);
    close_gap_->setEnabled(!separated);
    use_light_line_->setEnabled(!separated && light_line_available_);
    use_light_color_->setEnabled(light_color_available_);
    use_light_line_->setToolTip(light_line_available_
        ? QString{} : "灯箱中没有可用于填充的线参照");
    use_light_color_->setToolTip(light_color_available_
        ? QString{} : "灯箱中没有可用于填充的颜色参照");
    stop_if_leaked_->setEnabled(!separated);
    include_mode_->setEnabled(!separated);
    policy_note_->setText(value.fill_separated
        ? "分离填充按取样色扫描当前光栅平面；补缝、吞色线、灯箱线与漏色停止不参与。灯箱颜色仍可提供本次写入色。"
        : "指定色会把相连的所选色线纳入填充；指定色以外会把所选颜色作为边界。按住 Shift 可在单次操作中临时关闭吞色线。该临时状态由画布手势处理，不改写这里的设置。");
    if (close) {
        if (settings_.close_fill.pen_type < 0 || settings_.close_fill.pen_type > 3)
            policy_note_->setText("此范围模式无效，请重新选择范围。");
        else if (static_cast<int>(include.mode) < 0 || static_cast<int>(include.mode) > 1)
            policy_note_->setText("已保留配置中的吞色线模式；可选择无或指定色。当前仅支持光栅目标。");
        else if (settings_.close_fill.pen_type == 2)
            policy_note_->setText("逐点点击，回到起点、双击或按 Enter 完成；Esc 或右键撤回上一点。按住 Shift 完成时临时关闭吞色线。");
        else if (settings_.close_fill.pen_type == 3)
            policy_note_->setText("拖动圈出范围，松开完成；Esc 或右键撤回上一点。按住 Shift 完成时临时关闭吞色线。");
        else policy_note_->setText("按住 Shift 可临时关闭吞色线。当前支持光栅目标。");
    } else if (spread) {
        policy_note_->setText("延伸下笔处取样的颜色。固定起点时，每次移动都从最初下笔点延伸。当前支持光栅目标。");
    }
    update_color_buttons();
}

void FillOptions::update_color_buttons() {
    for (int index = 0; index < 6; ++index) {
        const auto value = active_include().color(index);
        const auto color = qcolor(value);
        const auto foreground = color.lightnessF() > 0.55 ? QStringLiteral("#202020")
                                                          : QStringLiteral("#ffffff");
        include_colors_[index]->setStyleSheet(
            QString("QPushButton { background:%1; color:%2; border:1px solid #777; }")
                .arg(color.name(QColor::HexRgb), foreground));
        include_colors_[index]->setText(QString{});
        include_colors_[index]->setAccessibleDescription(QString("RGBA16 %1, %2, %3, %4")
            .arg(value.r).arg(value.g).arg(value.b).arg(value.a));
        include_colors_[index]->setEnabled(
            active_include().mode != retas::IncludeFillMode::None &&
            !(active_tool_ == "BKT " && settings_.active_bucket().fill_separated));
    }
}

void FillOptions::choose_custom_color(int index) {
    if (index < 0 || index >= 6 || !include_colors_[index]->isEnabled()) return;
    const auto tag = active_tool_;
    const auto bank = settings_.current_set;
    const auto before = active_include().color(index);
    QColorDialog dialog(qcolor(before), this);
    dialog.setWindowTitle("吞色线颜色");
    dialog.setOption(QColorDialog::ShowAlphaChannel);
    // The picker may display an 8-bit approximation of a registered 16-bit
    // color. Accepting it unchanged must not quantize the stored value.
    const auto displayed_before = dialog.currentColor();
    if (dialog.exec() != QDialog::Accepted) return;
    const auto chosen = dialog.selectedColor();
    if (tag != active_tool_ || bank != settings_.current_set ||
        before != active_include().color(index) || !include_colors_[index]->isEnabled() ||
        !chosen.isValid() || chosen == displayed_before || chosen == qcolor(before)) return;
    active_include().color(index) = pixel(chosen);
    update_color_buttons();
    notify_changed();
}

void FillOptions::register_foreground(int index) {
    if (index < 0 || index >= 6 || !include_colors_[index]->isEnabled() ||
        active_include().color(index) == foreground_) return;
    active_include().color(index) = foreground_;
    update_color_buttons();
    notify_changed();
}

void FillOptions::notify_changed() {
    persist();
    if (changed) changed();
}

void FillOptions::set_settings(const retas::FillSettings& settings) {
    settings_ = settings;
    settings_.current_set = std::clamp(settings_.current_set, 0, 1);
    refresh_controls();
    persist();
}

retas::FillSettings FillOptions::settings() const {
    auto result = settings_;
    for (auto& bank : result.bucket_banks) {
        if (!light_line_available_) bank.use_light_line = 0;
        if (!light_color_available_) bank.use_light_color = 0;
    }
    return result;
}

void FillOptions::set_light_references_available(bool line_available,
                                                  bool color_available) {
    if (light_line_available_ == line_available &&
        light_color_available_ == color_available) return;
    light_line_available_ = line_available;
    light_color_available_ = color_available;
    refresh_controls();
    if (changed) changed();
}

void FillOptions::set_foreground(retas::Pixel color) {
    foreground_ = color;
    for (int index = 0; index < 6; ++index)
        include_colors_[index]->setToolTip(
            QString("单击选择颜色；右键登记当前绘图色 #%1%2%3")
                .arg(color.r >> 8, 2, 16, QLatin1Char('0'))
                .arg(color.g >> 8, 2, 16, QLatin1Char('0'))
                .arg(color.b >> 8, 2, 16, QLatin1Char('0')).toUpper());
}

} // namespace paintman

namespace paintman {
retas::IncludeFillSettings& FillOptions::active_include() {
    return active_tool_ == "CLFL" ? settings_.close_fill.include : settings_.active_bucket().include;
}

void FillOptions::set_active_tool(const QString& tag) {
    if (active_tool_ == tag) return;
    active_tool_ = tag;
    refresh_controls();
}

FillOptions::OptionState FillOptions::option_state(std::uint32_t id) const {
    if(active_tool_=="BKT "){
        switch(id){
        case 2501:case 2511:case 2512:case 2518:case 2519:case 2520:return OptionState::Enabled;
        default:return OptionState::Disabled;
        }
    }
    if (active_tool_ != "CLFL" && active_tool_ != "SPFL") return OptionState::Disabled;
    switch (id) {
    case 2502: case 2509: case 2513: case 2521: case 2522: return OptionState::Enabled;
    default: return OptionState::Disabled;
    }
}

FillOptions::OptionResult FillOptions::execute_option(std::uint32_t id) {
    if(active_tool_=="BKT "){
        if(option_state(id)==OptionState::Disabled)return {};
        auto& bucket=settings_.active_bucket();
        switch(id){
        case 2501:settings_.current_set=1-settings_.current_set;break;
        case 2511:bucket.close_gap_on=!bucket.close_gap_on;break;
        case 2512:bucket.stop_if_leaked=!bucket.stop_if_leaked;break;
        case 2518:bucket.use_light_line=!bucket.use_light_line;break;
        case 2519:bucket.use_light_color=!bucket.use_light_color;break;
        case 2520:bucket.fill_separated=!bucket.fill_separated;break;
        }
        refresh_controls();notify_changed();return {1,true};
    }
    const bool close = active_tool_ == "CLFL";
    if (!close && active_tool_ != "SPFL") return {};
    // SPFL sub_58DC60 advertises form/pressure/sync, but sub_58DC00 has
    // no execute cases for them. Query and mutation support are distinct.
    bool changed = false;
    if (close && id == 2502) {
        const auto next = std::int64_t(settings_.close_fill.pen_type) + 1;
        settings_.close_fill.pen_type = next > 3 ? 0 : static_cast<std::int32_t>(next);
        changed = true;
    } else if (close && id == 2509) {
        settings_.close_fill.pressure_on = !settings_.close_fill.pressure_on;changed = true;
    } else if (close && id == 2513) {
        settings_.close_fill.sync_view_scale = !settings_.close_fill.sync_view_scale;changed = true;
    } else if (id == 2521 || id == 2522) {
        const int direction = id == 2521 ? 1 : -1;
        if (settings_.use_mm_for_tools != 0) {
            auto& width = close ? settings_.close_fill.pen_width_mm : settings_.spread_fill.pen_width_mm;
            if (!std::isfinite(width)) return {};
            const auto next = std::clamp(width + direction * 0.1, 0.1, 20.0);
            changed = next != width;width = next;
        } else {
            auto& width = close ? settings_.close_fill.pen_width_px : settings_.spread_fill.pen_width_px;
            const auto next = static_cast<std::int32_t>(std::clamp<std::int64_t>(std::int64_t(width) + direction, 1, 200));
            changed = next != width;width = next;
        }
    } else return {};
    if (changed) {refresh_controls();notify_changed();}
    return {1, changed};
}
} // namespace paintman
