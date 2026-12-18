#include "filter_tool_options.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QKeyEvent>
#include <QWheelEvent>
#include <QPushButton>
#include "../preference_settings.hpp"
#include <QSignalBlocker>
#include <QSpinBox>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace paintman {
namespace {
// Original numeric edit uses one ordinary tick, or aligns the scaled value
// to the next multiple of ten for PageUp/PageDown and Shift+wheel.
template<class SpinBox> class FilterNumericBox final : public SpinBox {
    void step(bool up,bool large) {
        const double tick=this->singleStep();
        const double units=std::round(double(this->value())/tick);
        double next;
        if(large)next=(up?std::floor(units/10.0)+1:std::ceil(units/10.0)-1)*10.0;
        else next=units+(up?1.0:-1.0);
        this->setValue(decltype(this->value())(std::clamp(next*tick,double(this->minimum()),double(this->maximum()))));
    }
protected:
    void keyPressEvent(QKeyEvent* event) override {
        const auto key=event->key();
        if(key==Qt::Key_Up||key==Qt::Key_Down||key==Qt::Key_PageUp||key==Qt::Key_PageDown){
            this->interpretText();step(key==Qt::Key_Up||key==Qt::Key_PageUp,key==Qt::Key_PageUp||key==Qt::Key_PageDown);event->accept();return;
        }
        SpinBox::keyPressEvent(event);
    }
    void wheelEvent(QWheelEvent* event) override {
        if(event->angleDelta().y()!=0){this->interpretText();step(event->angleDelta().y()>0,event->modifiers().testFlag(Qt::ShiftModifier));event->accept();return;}
        SpinBox::wheelEvent(event);
    }
};
QString group(retas::FilterToolKind kind) { return kind == retas::FilterToolKind::Blur ? "Tool/BlurTool" : "Tool/DustTool"; }
QString size_key(retas::FilterToolKind kind) { return kind == retas::FilterToolKind::Blur ? "BlurSize" : "DustSize"; }
}
FilterToolOptions::FilterToolOptions(retas::FilterToolKind kind,QWidget* parent)
    : QWidget(parent),kind_(kind),settings_(retas::default_filter_tool_settings(kind)) {
    const bool blur=kind==retas::FilterToolKind::Blur;
    const QString prefix=blur?"blur-tool":"dust-tool";
    setObjectName(prefix+"-options");
    PreferenceSettings saved;use_mm_=saved.value("PrefInfo/UseMmForTool",0).toInt()!=0;saved.beginGroup(group(kind));
    const auto integer=[&](const QString& key,std::int32_t fallback){bool ok{};const auto n=saved.value(key,fallback).toLongLong(&ok);return ok?std::int32_t(std::clamp<qlonglong>(n,std::numeric_limits<std::int32_t>::min(),std::numeric_limits<std::int32_t>::max())):fallback;};
    settings_.range.pen_type=integer("PenType",0);settings_.range.pen_width_px=integer("PenWidthPx",30);
    settings_.range.pen_width_mm=saved.value("PenWidthMm",3.0).toDouble();settings_.range.pressure_on=integer("PressureOn",0);settings_.range.sync_view_scale=integer("SyncViewScale",0);
    settings_.size_mm=saved.value(size_key(kind)+"Mm",settings_.size_mm).toDouble();settings_.size_px=integer(size_key(kind)+"Px",settings_.size_px);
    if(!blur)settings_.dust_type=integer("DustType",0);
    auto* form=new QFormLayout(this);
    mode_=new QComboBox;mode_->setObjectName(prefix+"-form");mode_->addItems({"自由笔","矩形范围","多边形范围","套索范围"});form->addRow("作用范围",mode_);
    units_=new QComboBox;units_->setObjectName(prefix+"-units");units_->addItems({"像素","毫米"});form->addRow("工具尺寸单位",units_);
    range_px_=new FilterNumericBox<QSpinBox>;range_px_->setObjectName(prefix+"-width-px");range_px_->setRange(1,200);range_px_->setSuffix(" px");form->addRow("范围宽度",range_px_);
    range_mm_=new FilterNumericBox<QDoubleSpinBox>;range_mm_->setObjectName(prefix+"-width-mm");range_mm_->setRange(0.1,20);range_mm_->setDecimals(1);range_mm_->setSingleStep(0.1);range_mm_->setSuffix(" mm");form->addRow("范围宽度",range_mm_);
    pressure_=new QCheckBox("笔压控制范围宽度");pressure_->setObjectName(prefix+"-pressure");form->addRow(pressure_);
    sync_=new QCheckBox("范围宽度随视图倍率同步");sync_->setObjectName(prefix+"-sync");form->addRow(sync_);
    size_px_=new FilterNumericBox<QSpinBox>;size_px_->setObjectName(prefix+"-size-px");size_px_->setRange(1,blur?100:20);size_px_->setSuffix(" px");form->addRow(blur?"模糊尺寸":"除尘尺寸",size_px_);
    size_mm_=new FilterNumericBox<QDoubleSpinBox>;size_mm_->setObjectName(prefix+"-size-mm");size_mm_->setRange(0.1,blur?10.0:2.0);size_mm_->setDecimals(1);size_mm_->setSingleStep(0.1);size_mm_->setSuffix(" mm");form->addRow(blur?"模糊尺寸":"除尘尺寸",size_mm_);
    if(!blur){dust_type_=new QComboBox;dust_type_->setObjectName(prefix+"-type");dust_type_->addItems({"除去透明以外的点","除去透明的点","除去与周围不同颜色的点"});form->addRow("除尘对象",dust_type_);connect(dust_type_,&QComboBox::currentIndexChanged,this,[this](int n){if(n>=0){settings_.dust_type=n;publish();}});}
    note_=new QLabel;note_->setObjectName(prefix+"-note");note_->setWordWrap(true);form->addRow(note_);
    auto* defaults=new QPushButton(blur?"恢复模糊默认设置":"恢复除尘默认设置");defaults->setObjectName(prefix+"-defaults");form->addRow(defaults);
    connect(mode_,&QComboBox::currentIndexChanged,this,[this](int n){if(n>=0){settings_.range.pen_type=n;refresh_controls();publish();}});
    connect(units_,&QComboBox::currentIndexChanged,this,[this](int n){use_mm_=n==1;refresh_controls();PreferenceSettings().setValue("PrefInfo/UseMmForTool",int(use_mm_));if(units_changed)units_changed(use_mm_);});
    connect(range_px_,&QSpinBox::valueChanged,this,[this](int n){settings_.range.pen_width_px=n;publish();});
    connect(range_mm_,&QDoubleSpinBox::valueChanged,this,[this](double n){settings_.range.pen_width_mm=n;publish();});
    connect(size_px_,&QSpinBox::valueChanged,this,[this](int n){settings_.size_px=n;publish();});
    connect(size_mm_,&QDoubleSpinBox::valueChanged,this,[this](double n){settings_.size_mm=n;publish();});
    connect(pressure_,&QCheckBox::toggled,this,[this](bool n){settings_.range.pressure_on=n;publish();});
    connect(sync_,&QCheckBox::toggled,this,[this](bool n){settings_.range.sync_view_scale=n;publish();});
    connect(defaults,&QPushButton::clicked,this,[this]{set_settings(retas::default_filter_tool_settings(kind_));if(changed)changed();});
    refresh_controls();
}
void FilterToolOptions::refresh_controls(){
    const QSignalBlocker a(mode_),b(units_),c(range_px_),d(range_mm_),e(size_px_),f(size_mm_),g(pressure_),h(sync_);
    const auto& range=settings_.range;mode_->setCurrentIndex(range.pen_type>=0&&range.pen_type<=3?range.pen_type:-1);units_->setCurrentIndex(use_mm_?1:0);
    range_px_->setValue(range.pen_width_px);range_mm_->setValue(std::isfinite(range.pen_width_mm)?range.pen_width_mm:3.0);
    size_px_->setValue(settings_.size_px);size_mm_->setValue(std::isfinite(settings_.size_mm)?settings_.size_mm:retas::default_filter_tool_settings(kind_).size_mm);
    pressure_->setChecked(range.pressure_on!=0);sync_->setChecked(range.sync_view_scale!=0);
    if(dust_type_){const QSignalBlocker block(dust_type_);dust_type_->setCurrentIndex(settings_.dust_type>=0&&settings_.dust_type<=2?settings_.dust_type:-1);}
    auto* form=static_cast<QFormLayout*>(layout());form->setRowVisible(range_px_,!use_mm_);form->setRowVisible(range_mm_,use_mm_);form->setRowVisible(size_px_,!use_mm_);form->setRowVisible(size_mm_,use_mm_);
    range_px_->setEnabled(range.pen_type==0);range_mm_->setEnabled(range.pen_type==0);pressure_->setEnabled(range.pen_type==0);sync_->setEnabled(range.pen_type==0);
    const std::array<QString,4> notes{
        "划过要处理的部分，松笔时应用效果。Esc 取消。",
        "拖出矩形范围，松开时应用效果。Esc 取消。",
        "逐点点击围住范围；双击、Enter 或点击首点附近完成。Shift 按 45°约束。Esc 或右键撤回末点，剩一个点时取消。",
        "按住并拖动围住范围，松笔时闭合并应用效果。Shift 按 45°约束；Esc 或右键撤回末点，剩一个点时取消。"};
    note_->setText(range.pen_type>=0&&range.pen_type<4?notes[range.pen_type]:QString("范围模式无效，请重新选择。"));
}
void FilterToolOptions::persist()const{
    PreferenceSettings saved;saved.beginGroup(group(kind_));const auto& range=settings_.range;
    saved.setValue("PenType",range.pen_type);saved.setValue("PenWidthMm",range.pen_width_mm);saved.setValue("PenWidthPx",range.pen_width_px);saved.setValue("PressureOn",range.pressure_on);saved.setValue("SyncViewScale",range.sync_view_scale);
    saved.setValue(size_key(kind_)+"Mm",settings_.size_mm);saved.setValue(size_key(kind_)+"Px",settings_.size_px);if(kind_==retas::FilterToolKind::Dust)saved.setValue("DustType",settings_.dust_type);
}
void FilterToolOptions::publish(){persist();if(changed)changed();}
void FilterToolOptions::set_settings(retas::FilterToolSettings value){settings_=value;refresh_controls();persist();}
void FilterToolOptions::set_use_mm(bool value){if(use_mm_==value)return;use_mm_=value;refresh_controls();}
int FilterToolOptions::option_state(std::uint32_t id)const{
    switch(id){case 2502:case 2509:case 2513:case 2521:case 2522:return 1;default:return 2;}
}
retas::CommandOutcome FilterToolOptions::execute_option(std::uint32_t id){
    if(option_state(id)!=1)return {};
    auto& range=settings_.range;bool applied=true;
    if(id==2502){const auto next=std::int64_t(range.pen_type)+1;range.pen_type=next>3?0:std::int32_t(next);}
    else if(id==2509)range.pressure_on=!range.pressure_on;
    else if(id==2513)range.sync_view_scale=!range.sync_view_scale;
    else if(use_mm_){if(!std::isfinite(range.pen_width_mm))return {true,false,{}};const auto next=std::clamp(range.pen_width_mm+(id==2521?0.1:-0.1),0.1,20.0);applied=next!=range.pen_width_mm;range.pen_width_mm=next;}
    else{const auto next=std::int32_t(std::clamp<std::int64_t>(std::int64_t(range.pen_width_px)+(id==2521?1:-1),1,200));applied=next!=range.pen_width_px;range.pen_width_px=next;}
    if(applied){refresh_controls();publish();}return {true,applied,{}};
}
} // namespace paintman
