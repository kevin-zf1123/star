#include "line_color_options.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include "../preference_settings.hpp"
#include <QSignalBlocker>
#include <QSpinBox>
#include <algorithm>
#include <cmath>
#include <limits>
namespace paintman {
LineColorOptions::LineColorOptions(QWidget* parent):QWidget(parent){
    setObjectName("line-color-options");
    PreferenceSettings saved;use_mm_=saved.value("PrefInfo/UseMmForTool",0).toInt()!=0;
    saved.beginGroup("Tool/LineColorTool");
    const auto integer=[&](const char* key,int fallback){bool ok{};const auto n=saved.value(key,fallback).toLongLong(&ok);return ok?std::int32_t(std::clamp<qlonglong>(n,std::numeric_limits<std::int32_t>::min(),std::numeric_limits<std::int32_t>::max())):fallback;};
    settings_.pen_type=integer("PenType",0);settings_.pen_width_px=integer("PenWidthPx",30);
    settings_.pen_width_mm=saved.value("PenWidthMm",3.0).toDouble();
    settings_.pressure_on=integer("PressureOn",0);settings_.sync_view_scale=integer("SyncViewScale",0);settings_.whole_vector=integer("WholeVector",0);
    auto* form=new QFormLayout(this);
    mode_=new QComboBox;mode_->setObjectName("line-color-form");
    mode_->addItems({"自由笔","矩形范围","多边形范围","套索范围"});form->addRow("作用范围",mode_);
    units_=new QComboBox;units_->setObjectName("line-color-units");units_->addItems({"像素","毫米"});form->addRow("工具尺寸单位",units_);
    pixels_=new QSpinBox;pixels_->setObjectName("line-color-width-px");pixels_->setRange(1,200);pixels_->setSuffix(" px");form->addRow("范围宽度",pixels_);
    millimeters_=new QDoubleSpinBox;millimeters_->setObjectName("line-color-width-mm");millimeters_->setRange(0.1,20);millimeters_->setDecimals(2);millimeters_->setSingleStep(0.1);millimeters_->setSuffix(" mm");form->addRow("范围宽度",millimeters_);
    pressure_=new QCheckBox("笔压控制范围宽度");pressure_->setObjectName("line-color-pressure");form->addRow(pressure_);
    sync_=new QCheckBox("范围宽度随视图倍率同步");sync_->setObjectName("line-color-sync");form->addRow(sync_);
    whole_vector_=new QCheckBox("整条矢量线");whole_vector_->setObjectName("line-color-whole-vector");whole_vector_->setEnabled(false);whole_vector_->setToolTip("保留矢量配置；栅格线色不使用此参数。");form->addRow(whole_vector_);
    note_=new QLabel;note_->setWordWrap(true);note_->setObjectName("line-color-note");form->addRow(note_);
    auto* defaults=new QPushButton("恢复线色默认设置");defaults->setObjectName("line-color-defaults");form->addRow(defaults);
    connect(mode_,&QComboBox::currentIndexChanged,this,[this](int n){if(n>=0){settings_.pen_type=n;refresh_controls();publish();}});
    connect(units_,&QComboBox::currentIndexChanged,this,[this](int n){use_mm_=n==1;refresh_controls();PreferenceSettings().setValue("PrefInfo/UseMmForTool",int(use_mm_));if(units_changed)units_changed(use_mm_);});
    connect(pixels_,&QSpinBox::valueChanged,this,[this](int n){settings_.pen_width_px=n;publish();});
    connect(millimeters_,&QDoubleSpinBox::valueChanged,this,[this](double n){settings_.pen_width_mm=n;publish();});
    connect(pressure_,&QCheckBox::toggled,this,[this](bool n){settings_.pressure_on=n;publish();});
    connect(sync_,&QCheckBox::toggled,this,[this](bool n){settings_.sync_view_scale=n;publish();});
    connect(defaults,&QPushButton::clicked,this,[this]{set_settings({});if(changed)changed();});
    refresh_controls();
}
void LineColorOptions::refresh_controls(){
    const QSignalBlocker a(mode_),b(units_),c(pixels_),d(millimeters_),e(pressure_),f(sync_),g(whole_vector_);
    mode_->setCurrentIndex(settings_.pen_type>=0&&settings_.pen_type<=3?settings_.pen_type:-1);units_->setCurrentIndex(use_mm_?1:0);
    pixels_->setValue(settings_.pen_width_px);millimeters_->setValue(std::isfinite(settings_.pen_width_mm)?settings_.pen_width_mm:3.0);
    pressure_->setChecked(settings_.pressure_on!=0);sync_->setChecked(settings_.sync_view_scale!=0);whole_vector_->setChecked(settings_.whole_vector!=0);
    auto* form=static_cast<QFormLayout*>(layout());form->setRowVisible(pixels_,!use_mm_);form->setRowVisible(millimeters_,use_mm_);
    const std::array<QString,4> notes{
        "在目标平面上划过要换色的部分，松笔时使用当前颜色；透明度保持不变。Esc 取消。",
        "拖出矩形范围，松开时替换范围内的线色并保留透明度。Esc 取消。",
        "逐点点击围住范围；双击、Enter 或点击首点附近完成。Shift 按 45°约束。Esc 撤回末点，剩一个点时取消。",
        "按住并拖动围住范围，松笔时闭合换色。Shift 按 45°约束；Esc 撤回末点，剩一个点时取消。"};
    note_->setText(settings_.pen_type>=0&&settings_.pen_type<4?notes[settings_.pen_type]:QString("线色范围模式无效，请重新选择。"));
    pixels_->setEnabled(settings_.pen_type==0);millimeters_->setEnabled(settings_.pen_type==0);
    pressure_->setEnabled(settings_.pen_type==0);sync_->setEnabled(settings_.pen_type==0);
}
void LineColorOptions::persist()const{
    PreferenceSettings s;s.beginGroup("Tool/LineColorTool");s.setValue("PenType",settings_.pen_type);s.setValue("PenWidthMm",settings_.pen_width_mm);s.setValue("PenWidthPx",settings_.pen_width_px);
    s.setValue("PressureOn",settings_.pressure_on);s.setValue("SyncViewScale",settings_.sync_view_scale);s.setValue("WholeVector",settings_.whole_vector);
}
void LineColorOptions::publish(){persist();if(changed)changed();}
void LineColorOptions::set_settings(retas::LineColorSettings value){settings_=value;refresh_controls();persist();}
void LineColorOptions::set_use_mm(bool value){if(use_mm_==value)return;use_mm_=value;refresh_controls();}
int LineColorOptions::option_state(std::uint32_t id)const{
    switch(id){case 2502:case 2509:case 2513:case 2521:case 2522:return 1;default:return 2;}
}
retas::CommandOutcome LineColorOptions::execute_option(std::uint32_t id){
    if(option_state(id)!=1)return {};
    bool applied=true;
    if(id==2502){const auto next=std::int64_t(settings_.pen_type)+1;settings_.pen_type=next>3?0:std::int32_t(next);}
    else if(id==2509)settings_.pressure_on=!settings_.pressure_on;
    else if(id==2513)settings_.sync_view_scale=!settings_.sync_view_scale;
    else if(use_mm_){
        if(!std::isfinite(settings_.pen_width_mm))return {true,false,{}};
        const auto next=std::clamp(settings_.pen_width_mm+(id==2521?0.1:-0.1),0.1,20.0);applied=next!=settings_.pen_width_mm;settings_.pen_width_mm=next;
    }else{
        const auto next=std::int32_t(std::clamp<std::int64_t>(std::int64_t(settings_.pen_width_px)+(id==2521?1:-1),1,200));applied=next!=settings_.pen_width_px;settings_.pen_width_px=next;
    }
    if(applied){refresh_controls();publish();}
    return {true,applied,{}};
}
}
