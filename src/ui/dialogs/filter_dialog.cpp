#include "filter_dialog.hpp"
#include "retas/fill.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPointer>
#include <QApplication>
#include <QScopeGuard>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <stop_token>
#include <thread>

namespace paintman {
namespace {

QString filter_name(retas::FilterKind kind) {
    using enum retas::FilterKind;
    switch (kind) {
    case Contrast: return "对比度 / 亮度";
    case ToneCurve: return "色调曲线";
    case Level: return "色阶";
    case AutoContrast: return "自动对比度";
    case SharpHard: return "强锐化";
    case SharpSoft: return "柔锐化";
    case UnsharpMask: return "反遮罩锐化";
    case BlurHard: return "强模糊";
    case BlurSoft: return "柔模糊";
    case GaussianBlur: return "高斯模糊";
    case Hsv: return "色相 / 饱和度 / 明度";
    case ColorBalance: return "色彩平衡";
    case Dust: return "除尘";
    }
    return "滤镜";
}

QSpinBox* integer_box(QWidget* parent, int minimum, int maximum, int value,
                      const QString& object_name = {}) {
    auto* box = new QSpinBox(parent);
    box->setRange(minimum, maximum);
    box->setValue(value);
    if (!object_name.isEmpty()) box->setObjectName(object_name);
    return box;
}

QDoubleSpinBox* real_box(QWidget* parent, double minimum, double maximum,
                         double value, int decimals = 2,
                         const QString& suffix = {}) {
    auto* box = new QDoubleSpinBox(parent);
    box->setRange(minimum, maximum);
    box->setDecimals(decimals);
    box->setValue(value);
    box->setSuffix(suffix);
    return box;
}

double preview_factor(const retas::Raster& source){
    constexpr double longest=300;
    return std::min({1.0,longest/source.width,longest/source.height});
}
retas::Raster preview_raster(const retas::Raster& source) {
    const auto factor=preview_factor(source);
    const int width = std::max(1, static_cast<int>(std::round(source.width * factor)));
    const int height = std::max(1, static_cast<int>(std::round(source.height * factor)));
    retas::Raster result(width, height, source.depth, source.resolution * factor);
    result.color_order = source.color_order;
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
        const int sx = std::min(source.width - 1, static_cast<int>(x / factor));
        const int sy = std::min(source.height - 1, static_cast<int>(y / factor));
        const auto value = source.pixel(sx, sy);
        if (value != retas::Pixel{}) result.set_pixel(x, y, value);
    }
    return result;
}

QImage display_image(const retas::Raster& raster) {
    QImage image(raster.width, raster.height, QImage::Format_RGB32);
    for (int y = 0; y < raster.height; ++y) for (int x = 0; x < raster.width; ++x) {
        const auto value = raster.pixel(x, y);
        const int background = ((x / 8 + y / 8) & 1) ? 224 : 255;
        const auto composite = [&](std::uint16_t channel) {
            return int((std::uint64_t(channel) * value.a / 65535 +
                        std::uint64_t(background) * 257 * (65535 - value.a) / 65535) / 257);
        };
        image.setPixelColor(x, y, QColor(composite(value.r), composite(value.g), composite(value.b)));
    }
    return image;
}

} // namespace

FilterDialog::FilterDialog(const retas::DocumentData& snapshot,
                           retas::FilterKind kind,
                           retas::FilterSettings settings,
                           QWidget* parent,std::optional<retas::Rect> selection,std::optional<retas::RasterSelection> coverage,
                           std::shared_ptr<retas::FilterPreview> filter_preview)
    : FilterDialog(&snapshot, kind, std::move(settings), parent,selection,std::move(coverage),std::move(filter_preview)) {}

FilterDialog::FilterDialog(const retas::DocumentData* snapshot,
                           retas::FilterKind kind,
                           retas::FilterSettings settings,
                           QWidget* parent,std::optional<retas::Rect> selection,std::optional<retas::RasterSelection> coverage,
                           std::shared_ptr<retas::FilterPreview> filter_preview)
    : QDialog(parent), kind_(kind), settings_(std::move(settings)),selection_(selection),coverage_(std::move(coverage)),filter_preview_(std::move(filter_preview)) {
    if (snapshot) source_ = *snapshot;
    if (!retas::settings_match_filter(kind_, settings_))
        settings_ = retas::default_filter_settings(kind_);
    setWindowTitle(filter_name(kind_));
    setObjectName("filter-dialog");
    resize(560, 620);

    auto* layout = new QVBoxLayout(this);
    auto* parameters = new QGroupBox("参数", this);
    parameter_layout_ = new QVBoxLayout(parameters);
    layout->addWidget(parameters);
    build_controls();

    preview_enabled_ = new QCheckBox("预览", this);
    preview_enabled_->setObjectName("filter-preview-enabled");
    preview_enabled_->setChecked(source_.has_value());
    layout->addWidget(preview_enabled_);
    preview_ = new QLabel(this);
    preview_->setObjectName("filter-preview");
    preview_->setMinimumSize(300, 220);
    preview_->setAlignment(Qt::AlignCenter);
    preview_->setFrameShape(QFrame::StyledPanel);
    layout->addWidget(preview_, 1);
    status_ = new QLabel(this);
    status_->setObjectName("filter-status");
    status_->setWordWrap(true);
    layout->addWidget(status_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText("确定");
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] { accept_settings(); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(preview_enabled_, &QCheckBox::toggled, this, [this] { refresh_preview(); });
    refresh_preview();
}

void FilterDialog::build_controls() {
    auto refresh = [this] { refresh_preview(); };
    if (auto* value = std::get_if<retas::ContrastSettings>(&settings_)) {
        auto* form = new QFormLayout;
        auto* contrast = integer_box(this, -127, 127, value->contrast, "filter-contrast");
        auto* brightness = integer_box(this, -127, 127, value->brightness, "filter-brightness");
        form->addRow("对比度：", contrast); form->addRow("亮度：", brightness);
        parameter_layout_->addLayout(form);
        connect(contrast, &QSpinBox::valueChanged, this, [this, refresh](int v) {
            std::get<retas::ContrastSettings>(settings_).contrast = v; refresh();
        });
        connect(brightness, &QSpinBox::valueChanged, this, [this, refresh](int v) {
            std::get<retas::ContrastSettings>(settings_).brightness = v; refresh();
        });
        return;
    }
    if (std::holds_alternative<retas::LevelSettings>(settings_)) {
        auto* form = new QFormLayout;
        auto* channel = new QComboBox(this); channel->addItems({"RGB", "R", "G", "B"});
        channel->setObjectName("filter-level-channel"); form->addRow("通道：", channel);
        auto* high = integer_box(this, 1, 255, 255, "filter-level-high");
        auto* low = integer_box(this, 0, 254, 0, "filter-level-low");
        auto* output_high = integer_box(this, 0, 255, 255, "filter-level-output-high");
        auto* output_low = integer_box(this, 0, 255, 0, "filter-level-output-low");
        auto* gamma = real_box(this, 0.1, 9.99, 1.0, 2); gamma->setObjectName("filter-level-gamma");
        form->addRow("输入高值：", high); form->addRow("输入低值：", low);
        form->addRow("输出高值：", output_high); form->addRow("输出低值：", output_low);
        form->addRow("Gamma：", gamma); parameter_layout_->addLayout(form);
        auto load = [this, channel, high, low, output_high, output_low, gamma] {
            const auto& v = std::get<retas::LevelSettings>(settings_).channels[static_cast<std::size_t>(channel->currentIndex())];
            const QSignalBlocker a(high), b(low), c(output_high), d(output_low), e(gamma);
            high->setValue(v.high); low->setValue(v.low); output_high->setValue(v.output_high);
            output_low->setValue(v.output_low); gamma->setValue(v.gamma);
        };
        auto save = [this, channel, high, low, output_high, output_low, gamma, refresh] {
            auto& v = std::get<retas::LevelSettings>(settings_).channels[static_cast<std::size_t>(channel->currentIndex())];
            v.high = high->value(); v.low = low->value(); v.output_high = output_high->value();
            v.output_low = output_low->value(); v.gamma = gamma->value(); refresh();
        };
        connect(channel, &QComboBox::currentIndexChanged, this, [load] { load(); });
        connect(high, &QSpinBox::valueChanged, this, [save] { save(); });
        connect(low, &QSpinBox::valueChanged, this, [save] { save(); });
        connect(output_high, &QSpinBox::valueChanged, this, [save] { save(); });
        connect(output_low, &QSpinBox::valueChanged, this, [save] { save(); });
        connect(gamma, &QDoubleSpinBox::valueChanged, this, [save] { save(); });
        load(); return;
    }
    if (std::holds_alternative<retas::ToneCurveSettings>(settings_)) {
        auto* form = new QFormLayout;
        auto* interpolation = new QComboBox(this); interpolation->addItems({"B 样条", "贝兹"});
        interpolation->setCurrentIndex(std::get<retas::ToneCurveSettings>(settings_).interpolation);
        interpolation->setObjectName("filter-tone-interpolation");
        auto* channel = new QComboBox(this); channel->addItems({"RGB", "R", "G", "B"});
        form->addRow("插值：", interpolation); form->addRow("通道：", channel); parameter_layout_->addLayout(form);
        auto* table = new QTableWidget(this); table->setColumnCount(2); table->setHorizontalHeaderLabels({"输入", "输出"});
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch); table->setObjectName("filter-tone-points");
        parameter_layout_->addWidget(table);
        auto* row = new QHBoxLayout; auto* add = new QPushButton("添加点", this); auto* remove = new QPushButton("删除点", this);
        row->addWidget(add); row->addWidget(remove); row->addStretch(); parameter_layout_->addLayout(row);
        auto load = [this, channel, table] {
            const QSignalBlocker blocker(table); table->clearContents();
            const auto& points = std::get<retas::ToneCurveSettings>(settings_).curves[static_cast<std::size_t>(channel->currentIndex())].points;
            table->setRowCount(static_cast<int>(points.size()));
            for (int i = 0; i < static_cast<int>(points.size()); ++i) {
                table->setItem(i, 0, new QTableWidgetItem(QString::number(points[static_cast<std::size_t>(i)].x)));
                table->setItem(i, 1, new QTableWidgetItem(QString::number(points[static_cast<std::size_t>(i)].y)));
            }
        };
        connect(interpolation, &QComboBox::currentIndexChanged, this, [this, load, refresh](int index) {
            auto& value = std::get<retas::ToneCurveSettings>(settings_); value.interpolation = index;
            for (auto& curve : value.curves) curve.points = {{0, 0}, {255, 255}};
            load(); refresh();
        });
        connect(channel, &QComboBox::currentIndexChanged, this, [load] { load(); });
        connect(table, &QTableWidget::itemChanged, this, [this, channel, refresh](QTableWidgetItem* item) {
            bool ok{}; const int number = item->text().toInt(&ok);
            if (!ok || number < 0 || number > 255) return;
            auto& point = std::get<retas::ToneCurveSettings>(settings_).curves[static_cast<std::size_t>(channel->currentIndex())]
                              .points[static_cast<std::size_t>(item->row())];
            if (item->column() == 0) point.x = number; else point.y = number;
            refresh();
        });
        connect(add, &QPushButton::clicked, this, [this, channel, load, refresh] {
            auto& value = std::get<retas::ToneCurveSettings>(settings_);
            auto& points = value.curves[static_cast<std::size_t>(channel->currentIndex())].points;
            const std::size_t maximum = value.interpolation ? 4 : 32;
            if (points.size() >= maximum) return;
            std::size_t insert = 1;
            int widest = -1;
            for (std::size_t i = 1; i < points.size(); ++i)
                if (points[i].x - points[i - 1].x > widest) { widest = points[i].x - points[i - 1].x; insert = i; }
            points.insert(points.begin() + static_cast<std::ptrdiff_t>(insert),
                          {(points[insert - 1].x + points[insert].x) / 2,
                           (points[insert - 1].y + points[insert].y) / 2});
            load(); refresh();
        });
        connect(remove, &QPushButton::clicked, this, [this, channel, table, load, refresh] {
            auto& points = std::get<retas::ToneCurveSettings>(settings_).curves[static_cast<std::size_t>(channel->currentIndex())].points;
            const int selected = table->currentRow();
            if (points.size() > 2 && selected > 0 && selected + 1 < static_cast<int>(points.size())) {
                points.erase(points.begin() + selected); load(); refresh();
            }
        });
        load(); return;
    }
    if (auto* value = std::get_if<retas::UnsharpMaskSettings>(&settings_)) {
        auto* form = new QFormLayout;
        auto* range = integer_box(this, 1, 100, value->range, "filter-unsharp-range");
        auto* contain = integer_box(this, 0, 255, value->contain, "filter-unsharp-contain");
        auto* strength = integer_box(this, 1, 500, value->strength, "filter-unsharp-strength");
        form->addRow("范围：", range); form->addRow("阈值：", contain); form->addRow("强度：", strength); parameter_layout_->addLayout(form);
        connect(range, &QSpinBox::valueChanged, this, [this, refresh](int v) { std::get<retas::UnsharpMaskSettings>(settings_).range = v; refresh(); });
        connect(contain, &QSpinBox::valueChanged, this, [this, refresh](int v) { std::get<retas::UnsharpMaskSettings>(settings_).contain = v; refresh(); });
        connect(strength, &QSpinBox::valueChanged, this, [this, refresh](int v) { std::get<retas::UnsharpMaskSettings>(settings_).strength = v; refresh(); });
        return;
    }
    if (auto* value = std::get_if<retas::GaussianBlurSettings>(&settings_)) {
        auto* form = new QFormLayout; auto* unit = new QComboBox(this); unit->addItems({"毫米", "像素"}); unit->setCurrentIndex(value->use_millimeters ? 0 : 1);
        auto* mm = real_box(this, 0, 1000, value->size_mm, 2, " mm"); auto* px = integer_box(this, 0, 20000, value->size_px);
        unit->setObjectName("filter-gaussian-unit"); mm->setObjectName("filter-gaussian-mm"); px->setObjectName("filter-gaussian-px");
        form->addRow("单位：", unit); form->addRow("半径（毫米）：", mm); form->addRow("半径（像素）：", px); parameter_layout_->addLayout(form);
        auto update_enabled = [unit, mm, px] { mm->setEnabled(unit->currentIndex() == 0); px->setEnabled(unit->currentIndex() == 1); }; update_enabled();
        connect(unit, &QComboBox::currentIndexChanged, this, [this, update_enabled, refresh](int index) { std::get<retas::GaussianBlurSettings>(settings_).use_millimeters = index == 0; update_enabled(); refresh(); });
        connect(mm, &QDoubleSpinBox::valueChanged, this, [this, refresh](double v) { std::get<retas::GaussianBlurSettings>(settings_).size_mm = v; refresh(); });
        connect(px, &QSpinBox::valueChanged, this, [this, refresh](int v) { std::get<retas::GaussianBlurSettings>(settings_).size_px = v; refresh(); });
        return;
    }
    if (auto* value = std::get_if<retas::HsvSettings>(&settings_)) {
        auto* form = new QFormLayout; auto* hue = real_box(this, -180, 180, value->hue, 1, "°");
        auto* saturation = real_box(this, -100, 100, value->saturation, 1, "%"); auto* brightness = real_box(this, -100, 100, value->brightness, 1, "%");
        hue->setObjectName("filter-hsv-hue"); saturation->setObjectName("filter-hsv-saturation"); brightness->setObjectName("filter-hsv-brightness");
        form->addRow("色相：", hue); form->addRow("饱和度：", saturation); form->addRow("明度：", brightness); parameter_layout_->addLayout(form);
        connect(hue, &QDoubleSpinBox::valueChanged, this, [this, refresh](double v) { std::get<retas::HsvSettings>(settings_).hue = v; refresh(); });
        connect(saturation, &QDoubleSpinBox::valueChanged, this, [this, refresh](double v) { std::get<retas::HsvSettings>(settings_).saturation = v; refresh(); });
        connect(brightness, &QDoubleSpinBox::valueChanged, this, [this, refresh](double v) { std::get<retas::HsvSettings>(settings_).brightness = v; refresh(); });
        return;
    }
    if (auto* value = std::get_if<retas::ColorBalanceSettings>(&settings_)) {
        auto* form = new QFormLayout; auto* red = real_box(this, -100, 100, value->red, 1); auto* green = real_box(this, -100, 100, value->green, 1); auto* blue = real_box(this, -100, 100, value->blue, 1);
        auto* keep = new QCheckBox("保留亮度（兼容设置）", this); keep->setChecked(value->keep_luminosity != 0);
        red->setObjectName("filter-balance-red"); green->setObjectName("filter-balance-green"); blue->setObjectName("filter-balance-blue"); keep->setObjectName("filter-balance-keep");
        form->addRow("红：", red); form->addRow("绿：", green); form->addRow("蓝：", blue); form->addRow({}, keep); parameter_layout_->addLayout(form);
        connect(red, &QDoubleSpinBox::valueChanged, this, [this, refresh](double v) { std::get<retas::ColorBalanceSettings>(settings_).red = v; refresh(); });
        connect(green, &QDoubleSpinBox::valueChanged, this, [this, refresh](double v) { std::get<retas::ColorBalanceSettings>(settings_).green = v; refresh(); });
        connect(blue, &QDoubleSpinBox::valueChanged, this, [this, refresh](double v) { std::get<retas::ColorBalanceSettings>(settings_).blue = v; refresh(); });
        connect(keep, &QCheckBox::toggled, this, [this, refresh](bool v) { std::get<retas::ColorBalanceSettings>(settings_).keep_luminosity = v ? 1 : 0; refresh(); });
        return;
    }
    if (auto* value = std::get_if<retas::DustSettings>(&settings_)) {
        auto* form = new QFormLayout; auto* mode = new QComboBox(this); mode->addItems({"除去透明以外的点", "除去透明的点", "除去与周围不同颜色的点"});
        mode->setCurrentIndex(static_cast<int>(value->mode)); auto* unit = new QComboBox(this); unit->addItems({"毫米", "像素"}); unit->setCurrentIndex(value->use_millimeters ? 0 : 1);
        auto* mm = real_box(this, 0, 1000, value->size_mm, 2, " mm"); auto* px = integer_box(this, 0, 20000, value->size_px);
        mode->setObjectName("filter-dust-mode"); unit->setObjectName("filter-dust-unit"); mm->setObjectName("filter-dust-mm"); px->setObjectName("filter-dust-px");
        form->addRow("目标：", mode); form->addRow("单位：", unit); form->addRow("尺寸（毫米）：", mm); form->addRow("尺寸（像素）：", px); parameter_layout_->addLayout(form);
        auto update_enabled = [unit, mm, px] { mm->setEnabled(unit->currentIndex() == 0); px->setEnabled(unit->currentIndex() == 1); }; update_enabled();
        connect(mode, &QComboBox::currentIndexChanged, this, [this, refresh](int v) { std::get<retas::DustSettings>(settings_).mode = static_cast<retas::DustMode>(v); refresh(); });
        connect(unit, &QComboBox::currentIndexChanged, this, [this, update_enabled, refresh](int v) { std::get<retas::DustSettings>(settings_).use_millimeters = v == 0; update_enabled(); refresh(); });
        connect(mm, &QDoubleSpinBox::valueChanged, this, [this, refresh](double v) { std::get<retas::DustSettings>(settings_).size_mm = v; refresh(); });
        connect(px, &QSpinBox::valueChanged, this, [this, refresh](int v) { std::get<retas::DustSettings>(settings_).size_px = v; refresh(); });
        return;
    }
    auto* label = new QLabel("此滤镜使用原版固定参数。", this);
    label->setWordWrap(true); parameter_layout_->addWidget(label);
}

void FilterDialog::refresh_preview() {
    if (!preview_ || !status_) return;
    if (!preview_enabled_ || !preview_enabled_->isChecked()) {
        preview_->setPixmap({}); preview_->setText("预览已关闭"); status_->clear(); return;
    }
    if (!source_) {
        preview_->setPixmap({}); preview_->setText("当前没有可预览的栅格平面");
        status_->setText("参数仍可保存；没有目标时不会修改文档。"); return;
    }
    const auto* plane = source_->active_plane();
    if (!plane || !plane->raster || !plane->raster->can_edit()) {
        preview_->setPixmap({}); preview_->setText("当前平面不支持栅格预览");
        status_->setText("矢量、文字和调整图层需要各自的滤镜适配器。"); return;
    }
    auto raster = preview_raster(*plane->raster);
    auto preview_settings = settings_;
    const double preview_scale=preview_factor(*plane->raster);
    if (auto* gaussian = std::get_if<retas::GaussianBlurSettings>(&preview_settings)) {
        if (!gaussian->use_millimeters)
            gaussian->size_px = std::max(0, int(std::round(gaussian->size_px * preview_scale)));
    }
    if (auto* unsharp = std::get_if<retas::UnsharpMaskSettings>(&preview_settings))
        unsharp->range = std::clamp(int(std::round(unsharp->range * preview_scale)), 1, 24);
    if (auto* dust = std::get_if<retas::DustSettings>(&preview_settings); dust && !dust->use_millimeters)
        dust->size_px = std::max(0, int(std::round(dust->size_px * preview_scale)));
    retas::FilterResult result;
    if(selection_||coverage_){
        const auto& layer=source_->layers[std::size_t(source_->current_layer)];
        const auto local=selection_?retas::raster_local_rect(layer,*plane->raster,*selection_):retas::Rect{0,0,plane->raster->width,plane->raster->height};
        const auto x=std::int64_t(local.x),y=std::int64_t(local.y);
        // Preview samples floor(x/factor). A source half-open interval
        // therefore selects [ceil(left*factor),ceil(right*factor)).
        const auto scaled=[&](std::int64_t value,int limit){
            return int(std::clamp(std::ceil(value*preview_scale),0.0,double(limit)));
        };
        const auto left=scaled(x,raster.width),top=scaled(y,raster.height);
        const auto right=local.width>0?scaled(x+local.width,raster.width):left;
        const auto bottom=local.height>0?scaled(y+local.height,raster.height):top;
        std::optional<retas::RasterSelection> preview_coverage;
        if(coverage_){
            auto mask=std::make_shared<retas::BinaryMask>(raster.width,raster.height);
            for(int py=0;py<raster.height;++py)for(int px=0;px<raster.width;++px){
                const auto sx=std::min(plane->raster->width-1,int(px/preview_scale));
                const auto sy=std::min(plane->raster->height-1,int(py/preview_scale));
                if(coverage_->contains(sx,sy))mask->set(px,py);
            }
            preview_coverage=retas::project_selection({retas::SelectionLayerState::Mask,{0,0,raster.width,raster.height},{},std::move(mask)},
                {},raster.width,raster.height);
        }
        result=retas::apply_filter_region(raster,kind_,preview_settings,
            retas::Rect{left,top,right-left,bottom-top},
            retas::FilterExecutionOptions{plane->common.opacity_mode==5,plane->common.opacity_mode==4},{},preview_coverage);
    }else result=retas::apply_filter(raster,kind_,preview_settings,
        retas::FilterExecutionOptions{plane->common.opacity_mode==5,plane->common.opacity_mode==4});
    if (result.rejected()) {
        preview_->setPixmap({}); preview_->setText("无法生成预览");
        status_->setText(QString::fromStdString(result.error)); return;
    }
    preview_->setText({});
    preview_->setPixmap(QPixmap::fromImage(display_image(raster)));
    status_->setText(result.modified() ? QString("预览改变 %1 个像素").arg(result.changed_pixels)
                                      : QString("当前参数不会改变预览像素"));
}

void FilterDialog::accept_settings() {
    accepted_output_.reset();
    result_ = {};
    // Validate settings even on PaintMan's admitted settings-only route.
    retas::Raster validation_raster(1, 1);
    const auto validation = retas::apply_filter(validation_raster, kind_, settings_);
    if (validation.rejected()) {
        result_ = validation;
        QMessageBox::warning(this, "参数无效", QString::fromStdString(result_.error));
        return;
    }
    if (source_) {
        auto output = filter_preview_?retas::DocumentData{}:*source_;
        std::stop_source stop;
        const QPointer<FilterDialog> alive(this);
        QPointer<QProgressDialog> progress=new QProgressDialog("正在应用滤镜…","取消",0,0,this);
        const auto dispose=qScopeGuard([&]{if(progress)delete progress.data();});
        progress->setWindowTitle(filter_name(kind_));
        progress->setWindowModality(Qt::WindowModal);
        progress->setMinimumDuration(0);
        progress->setAutoClose(false);
        progress->setAutoReset(false);
        connect(progress,&QProgressDialog::canceled,this,[stop]() mutable {stop.request_stop();});
        const auto execution_kind=kind_;
        const auto execution_settings=settings_;
        const auto execution_selection=selection_;
        const auto execution_coverage=coverage_;
        const auto filter_preview=filter_preview_;
        const bool cached_preview=preview_enabled_&&preview_enabled_->isChecked();
        retas::FilterResult execution_result;
        std::jthread worker([&output,&execution_result,execution_kind,execution_settings,execution_selection,execution_coverage,filter_preview,cached_preview,progress,token=stop.get_token()]{
            if(filter_preview){
                const auto result=filter_preview->run(execution_settings,cached_preview,token);
                execution_result={result.rejected()?retas::FilterStatus::Rejected:result.cancelled()?retas::FilterStatus::Cancelled:
                    (cached_preview||result.applied())?retas::FilterStatus::Applied:retas::FilterStatus::Unchanged,result.changed_pixels,result.error};
            }else execution_result=retas::apply_filter_region(output,execution_kind,execution_settings,execution_selection,token,execution_coverage);
            // Read the weak GUI pointer only on the GUI thread. The dialog or
            // its parent may have disappeared while the worker was running.
            QMetaObject::invokeMethod(qApp,[progress]{if(progress)progress->accept();},Qt::QueuedConnection);
        });
        const int progress_result=progress->exec();
        if(!alive||!progress||progress_result!=QDialog::Accepted)stop.request_stop();
        worker.join();
        if(!alive)return;
        result_=std::move(execution_result);
        if (result_.rejected()) {
            QMessageBox::warning(this, "无法应用滤镜", QString::fromStdString(result_.error));
            return;
        }
        if (result_.cancelled() || stop.stop_requested()) {
            status_->setText("已取消；文档像素未修改。");
            return;
        }
        if(!filter_preview)accepted_output_ = std::move(output);
        settings_=execution_settings;
    }
    QDialog::accept();
}

} // namespace paintman
