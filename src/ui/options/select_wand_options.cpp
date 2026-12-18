#include "select_wand_options.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QFormLayout>
#include <QLabel>
#include "../preference_settings.hpp"
#include <QSignalBlocker>
#include <algorithm>
#include <limits>

namespace paintman {
SelectWandOptions::SelectWandOptions(QWidget* parent):QWidget(parent){
    setObjectName("select-wand-options");PreferenceSettings saved;saved.beginGroup("Tool/SelectWandTool");
    const auto integer=[&](const char* key,int fallback){bool ok{};const auto value=saved.value(key,fallback).toLongLong(&ok);
        return ok?std::int32_t(std::clamp<qlonglong>(value,std::numeric_limits<std::int32_t>::min(),std::numeric_limits<std::int32_t>::max())):fallback;};
    settings_.create_type=integer("CreateType",0);settings_.move_image=integer("MoveImage",0);settings_.close_gap_on=integer("CloseGapOn",0);
    settings_.close_gap_mm=saved.value("CloseGapDistMm",0.5).toDouble();settings_.close_gap_px=integer("CloseGapDistPx",5);settings_.color_margin=integer("ColorMargin",0);
    auto* layout=new QFormLayout(this);
    combine_=new QComboBox;combine_->setObjectName("select-wand-combine");combine_->addItems({"新建选择","添加到当前选择","从当前选择删除","在当前选择中选择"});layout->addRow("组合方式",combine_);
    move_image_=new QCheckBox("移动图像");move_image_->setObjectName("select-wand-move-image");layout->addRow(move_image_);
    close_gap_=new QCheckBox("补缝");close_gap_->setObjectName("select-wand-close-gap");layout->addRow(close_gap_);
    gap_=new QDoubleSpinBox;gap_->setObjectName("select-wand-gap");layout->addRow("补缝距离",gap_);
    margin_=new QSpinBox;margin_->setObjectName("select-wand-margin");margin_->setRange(0,254);layout->addRow("颜色容差",margin_);
    auto* note=new QLabel("点击选择相邻的相似颜色。已有选区时，Shift 添加，Alt 删除，Shift+Alt 取交集；点击选区内部可移动。");note->setWordWrap(true);layout->addRow(note);
    connect(combine_,&QComboBox::currentIndexChanged,this,[this](int value){if(value>=0){settings_.create_type=value;refresh_controls();publish();}});
    connect(move_image_,&QCheckBox::toggled,this,[this](bool value){settings_.move_image=value;publish();});
    connect(close_gap_,&QCheckBox::toggled,this,[this](bool value){settings_.close_gap_on=value;refresh_controls();publish();});
    connect(gap_,&QDoubleSpinBox::valueChanged,this,[this](double value){if(metric_)settings_.close_gap_mm=value;else settings_.close_gap_px=int(value);publish();});
    connect(margin_,&QSpinBox::valueChanged,this,[this](int value){settings_.color_margin=value;publish();});refresh_controls();
}
void SelectWandOptions::refresh_controls(){
    const QSignalBlocker a(combine_),b(move_image_),c(close_gap_),d(gap_),e(margin_);
    combine_->setCurrentIndex(settings_.create_type>=0&&settings_.create_type<=3?settings_.create_type:-1);
    move_image_->setChecked(settings_.move_image!=0);move_image_->setEnabled(settings_.create_type==0);close_gap_->setChecked(settings_.close_gap_on!=0);
    gap_->setDecimals(metric_?1:0);gap_->setRange(metric_?1.0:0.0,metric_?5.0:50.0);gap_->setSingleStep(metric_?0.1:1.0);
    gap_->setSuffix(metric_?" mm":" px");gap_->setValue(metric_?settings_.close_gap_mm:settings_.close_gap_px);gap_->setEnabled(settings_.close_gap_on!=0);
    // The native metric editor range starts at 1mm while its provider default
    // is .5mm. Merely opening/switching controls must not rewrite that default.
    margin_->setValue(settings_.color_margin);
}
void SelectWandOptions::persist() const {
    PreferenceSettings saved;saved.beginGroup("Tool/SelectWandTool");saved.setValue("CreateType",settings_.create_type);saved.setValue("MoveImage",settings_.move_image);
    saved.setValue("CloseGapOn",settings_.close_gap_on);saved.setValue("CloseGapDistMm",settings_.close_gap_mm);saved.setValue("CloseGapDistPx",settings_.close_gap_px);saved.setValue("ColorMargin",settings_.color_margin);
}
void SelectWandOptions::publish(){persist();if(changed)changed();}
void SelectWandOptions::set_settings(retas::SelectWandSettings settings){settings_=settings;refresh_controls();persist();}
void SelectWandOptions::set_metric(bool metric){metric_=metric;refresh_controls();}
int SelectWandOptions::option_state(std::uint32_t id) const {return id==2503||id==2511||id==2517?1:2;}
retas::CommandOutcome SelectWandOptions::execute_option(std::uint32_t id){
    if(option_state(id)!=1)return {};
    if(id==2511)settings_.close_gap_on=!settings_.close_gap_on;
    else if(id==2517)settings_.move_image=!settings_.move_image;
    else settings_.create_type=int((std::int64_t(settings_.create_type)+1)%3);
    refresh_controls();publish();return {true,true,{}};
}
}
