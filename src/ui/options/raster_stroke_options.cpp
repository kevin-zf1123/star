#include "raster_stroke_options.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include "../preference_settings.hpp"
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <limits>

namespace paintman {
namespace {
int stored_int(PreferenceSettings& store,const char* key,int fallback){
    bool valid=false;const auto value=store.value(QLatin1String(key),fallback).toLongLong(&valid);
    return valid?int(std::clamp<qlonglong>(value,std::numeric_limits<int>::min(),std::numeric_limits<int>::max())):fallback;
}
double stored_width(PreferenceSettings& store,double fallback){
    bool valid=false;const auto value=store.value("PenWidthMm",fallback).toDouble(&valid);
    return valid&&std::isfinite(value)?value:fallback;
}
void load_shared(PreferenceSettings& store,retas::RasterStrokeSettings& settings){
    settings.width_mm=stored_width(store,settings.width_mm);
    settings.width_px=stored_int(store,"PenWidthPx",settings.width_px);
    settings.pressure_on=stored_int(store,"PressureOn",settings.pressure_on)!=0;
}
void save_shared(PreferenceSettings& store,const retas::RasterStrokeSettings& settings){
    store.setValue("PenWidthMm",settings.width_mm);store.setValue("PenWidthPx",settings.width_px);
    store.setValue("PressureOn",int(settings.pressure_on));
}
}

RasterStrokeOptions::RasterStrokeOptions(QWidget* parent):QWidget(parent){
    setObjectName("raster-stroke-options");use_mm_=PreferenceSettings{}.value("PrefInfo/UseMmForTool",0).toInt()!=0;load(active_tool_);
    auto* root=new QVBoxLayout(this);root->setContentsMargins(6,6,6,6);root->setSpacing(6);
    common_form_=new QFormLayout;root->addLayout(common_form_);
    units_=new QComboBox(this);units_->setObjectName("raster-stroke-units");units_->addItems({"像素","毫米"});common_form_->addRow("工具单位",units_);
    width_px_=new QSpinBox(this);width_px_->setObjectName("raster-stroke-width-px");width_px_->setRange(1,200);width_px_->setSuffix(" px");common_form_->addRow("笔刷直径",width_px_);
    width_mm_=new QDoubleSpinBox(this);width_mm_->setObjectName("raster-stroke-width-mm");width_mm_->setRange(0.1,20);width_mm_->setDecimals(1);width_mm_->setSingleStep(0.1);width_mm_->setSuffix(" mm");common_form_->addRow("笔刷直径",width_mm_);
    pressure_=new QCheckBox("笔压控制大小",this);pressure_->setObjectName("raster-stroke-pressure");common_form_->addRow(pressure_);
    auto* brush=new QGroupBox("画笔",this);brush_group_=brush;root->addWidget(brush);auto* brush_form=new QFormLayout(brush);
    sampling_=new QCheckBox("启用采样",brush);sampling_->setObjectName("raster-stroke-sampling");brush_form->addRow(sampling_);
    sampling_level_=new QSpinBox(brush);sampling_level_->setObjectName("raster-stroke-sampling-level");sampling_level_->setRange(1,20);brush_form->addRow("采样等级",sampling_level_);
    pattern_=new QComboBox(brush);pattern_->setObjectName("raster-stroke-pattern");pattern_->addItem("方形",0);pattern_->addItem("圆形",1);brush_form->addRow("笔尖形状",pattern_);
    mask_=new QCheckBox("掩模模式",brush);mask_->setObjectName("raster-stroke-mask");brush_form->addRow(mask_);
    auto* airbrush=new QGroupBox("喷枪",this);airbrush_group_=airbrush;root->addWidget(airbrush);auto* air_form=new QFormLayout(airbrush);
    hardness_=new QSpinBox(airbrush);hardness_->setObjectName("raster-stroke-hardness");hardness_->setRange(0,100);air_form->addRow("硬度",hardness_);
    interval_=new QSpinBox(airbrush);interval_->setObjectName("raster-stroke-interval");interval_->setRange(1,1000);air_form->addRow("间隔",interval_);
    fade_=new QCheckBox("淡出",airbrush);fade_->setObjectName("raster-stroke-fade");air_form->addRow(fade_);
    fade_step_=new QSpinBox(airbrush);fade_step_->setObjectName("raster-stroke-fade-step");fade_step_->setRange(0,100);air_form->addRow("淡出步数",fade_step_);
    opacity_pressure_=new QCheckBox("笔压控制不透明度",airbrush);opacity_pressure_->setObjectName("raster-stroke-opacity-pressure");air_form->addRow(opacity_pressure_);
    repeat_=new QCheckBox("停留时连续喷涂",airbrush);repeat_->setObjectName("raster-stroke-repeat");air_form->addRow(repeat_);root->addStretch();
    connect(units_,&QComboBox::currentIndexChanged,this,[this](int index){use_mm_=index==1;PreferenceSettings{}.setValue("PrefInfo/UseMmForTool",int(use_mm_));refresh_controls();notify_changed();});
    connect(width_px_,&QSpinBox::valueChanged,this,[this](int value){active_settings().width_px=value;notify_changed();});
    connect(width_mm_,&QDoubleSpinBox::valueChanged,this,[this](double value){active_settings().width_mm=value;notify_changed();});
    connect(pressure_,&QCheckBox::toggled,this,[this](bool value){active_settings().pressure_on=value;notify_changed();});
    connect(sampling_,&QCheckBox::toggled,this,[this](bool value){brush_.sampling_on=value;refresh_controls();notify_changed();});
    connect(sampling_level_,&QSpinBox::valueChanged,this,[this](int value){brush_.sampling_level=value;notify_changed();});
    connect(pattern_,&QComboBox::currentIndexChanged,this,[this](int index){brush_.pattern_raw=pattern_->itemData(index).toInt();notify_changed();});
    connect(mask_,&QCheckBox::toggled,this,[this](bool value){brush_.mask_mode_raw=value;notify_changed();});
    connect(hardness_,&QSpinBox::valueChanged,this,[this](int value){airbrush_.hardness=value;notify_changed();});
    connect(interval_,&QSpinBox::valueChanged,this,[this](int value){airbrush_.interval=value;notify_changed();});
    connect(fade_,&QCheckBox::toggled,this,[this](bool value){airbrush_.fade_on=value;refresh_controls();notify_changed();});
    connect(fade_step_,&QSpinBox::valueChanged,this,[this](int value){airbrush_.fade_step=value;notify_changed();});
    connect(opacity_pressure_,&QCheckBox::toggled,this,[this](bool value){airbrush_.pressure_on_opacity=value;notify_changed();});
    connect(repeat_,&QCheckBox::toggled,this,[this](bool value){airbrush_.stationary_repeat=value;notify_changed();});
    refresh_controls();
}
RasterStrokeOptions::~RasterStrokeOptions(){persist(active_tool_);}
void RasterStrokeOptions::load(const QString& tool){
    PreferenceSettings store;
    if(tool=="BRSH"){
    store.beginGroup("Tool/BrushTool");load_shared(store,brush_);
    brush_.sampling_on=stored_int(store,"SamplingOn",brush_.sampling_on)!=0;brush_.sampling_level=stored_int(store,"SamplingLevel",brush_.sampling_level);
    brush_.pattern_raw=stored_int(store,"Pattern",brush_.pattern_raw);brush_.mask_mode_raw=stored_int(store,"MaskMode",brush_.mask_mode_raw);
    }else if(tool=="ABRS"){
    store.beginGroup("Tool/AirbrushTool");load_shared(store,airbrush_);
    airbrush_.hardness=stored_int(store,"Hardness",airbrush_.hardness);airbrush_.interval=stored_int(store,"Interval",airbrush_.interval);
    airbrush_.fade_on=stored_int(store,"FadeOn",airbrush_.fade_on)!=0;airbrush_.fade_step=stored_int(store,"FadeStep",airbrush_.fade_step);
    airbrush_.pressure_on_opacity=stored_int(store,"PressureOnOpacity",airbrush_.pressure_on_opacity)!=0;
    airbrush_.stationary_repeat=stored_int(store,"AirbrushOn",airbrush_.stationary_repeat)!=0;
    }
}
void RasterStrokeOptions::persist(const QString& tool) const{
    PreferenceSettings store;
    if(tool=="BRSH"){
    store.beginGroup("Tool/BrushTool");save_shared(store,brush_);
    store.setValue("SamplingOn",int(brush_.sampling_on));store.setValue("SamplingLevel",brush_.sampling_level);
    store.setValue("Pattern",brush_.pattern_raw);store.setValue("MaskMode",brush_.mask_mode_raw);
    }else if(tool=="ABRS"){
    store.beginGroup("Tool/AirbrushTool");save_shared(store,airbrush_);
    store.setValue("Hardness",airbrush_.hardness);store.setValue("Interval",airbrush_.interval);store.setValue("FadeOn",int(airbrush_.fade_on));
    store.setValue("FadeStep",airbrush_.fade_step);store.setValue("PressureOnOpacity",int(airbrush_.pressure_on_opacity));store.setValue("AirbrushOn",int(airbrush_.stationary_repeat));
    }
}
retas::RasterStrokeSettings& RasterStrokeOptions::active_settings(){return active_tool_=="ABRS"?static_cast<retas::RasterStrokeSettings&>(airbrush_):brush_;}
retas::RasterStrokeSettings RasterStrokeOptions::settings() const{return active_tool_=="ABRS"?static_cast<const retas::RasterStrokeSettings&>(airbrush_):brush_;}
void RasterStrokeOptions::refresh_controls(){
    const QSignalBlocker units_block(units_),px_block(width_px_),mm_block(width_mm_),pressure_block(pressure_),sampling_block(sampling_),level_block(sampling_level_),pattern_block(pattern_),mask_block(mask_),hardness_block(hardness_),interval_block(interval_),fade_block(fade_),step_block(fade_step_),opacity_block(opacity_pressure_),repeat_block(repeat_);
    const auto current=settings();units_->setCurrentIndex(use_mm_?1:0);width_px_->setValue(current.width_px);width_mm_->setValue(current.width_mm);pressure_->setChecked(current.pressure_on);
    common_form_->setRowVisible(width_px_,!use_mm_);common_form_->setRowVisible(width_mm_,use_mm_);
    sampling_->setChecked(brush_.sampling_on);sampling_level_->setValue(brush_.sampling_level);sampling_level_->setEnabled(brush_.sampling_on);
    pattern_->setCurrentIndex(brush_.pattern_raw==1?1:0);mask_->setChecked(brush_.mask_mode_raw!=0);
    hardness_->setValue(airbrush_.hardness);interval_->setValue(airbrush_.interval);fade_->setChecked(airbrush_.fade_on);
    fade_step_->setValue(airbrush_.fade_step);fade_step_->setEnabled(airbrush_.fade_on);opacity_pressure_->setChecked(airbrush_.pressure_on_opacity);repeat_->setChecked(airbrush_.stationary_repeat);
    brush_group_->setVisible(active_tool_=="BRSH");airbrush_group_->setVisible(active_tool_=="ABRS");setEnabled(active_tool_=="BRSH"||active_tool_=="ABRS");
}
void RasterStrokeOptions::notify_changed(){const auto callback=changed;if(callback)callback();}
void RasterStrokeOptions::set_brush_settings(const retas::BrushToolSettings& settings){brush_=settings;refresh_controls();}
void RasterStrokeOptions::set_airbrush_settings(const retas::AirbrushToolSettings& settings){airbrush_=settings;refresh_controls();}
void RasterStrokeOptions::set_active_tool(const QString& tool){if(tool==active_tool_)return;persist(active_tool_);load(tool);active_tool_=tool;refresh_controls();}
void RasterStrokeOptions::set_use_mm(bool value){use_mm_=value;refresh_controls();}
RasterStrokeOptions::OptionState RasterStrokeOptions::option_state(std::uint32_t id) const{
    if(active_tool_!="BRSH"&&active_tool_!="ABRS")return OptionState::Disabled;
    if(id==2507||id==2509||id==2521||id==2522||(id==2502&&active_tool_=="BRSH"))return OptionState::Enabled;
    return OptionState::Disabled;
}
RasterStrokeOptions::OptionResult RasterStrokeOptions::execute_option(std::uint32_t id){
    if(option_state(id)==OptionState::Disabled)return {};
    auto& current=active_settings();bool mutated=true;
    if(id==2502)current.pattern_raw=current.pattern_raw==1?0:1;
    else if(id==2507)current.sampling_on=!current.sampling_on;
    else if(id==2509)current.pressure_on=!current.pressure_on;
    else if(use_mm_){
        if(!std::isfinite(current.width_mm))return {};
        const auto next=std::clamp(current.width_mm+(id==2521?0.1:-0.1),0.1,20.0);mutated=next!=current.width_mm;current.width_mm=next;
    }else{
        const auto next=int(std::clamp<std::int64_t>(std::int64_t(current.width_px)+(id==2521?1:-1),1,200));mutated=next!=current.width_px;current.width_px=next;
    }
    if(mutated){refresh_controls();notify_changed();}return {1,mutated};
}
RasterStrokeOptions::OptionResult RasterStrokeOptions::repeat_tool_shortcut(){
    if(active_tool_!="BRSH")return {};
    brush_.mask_mode_raw=!brush_.mask_mode_raw;refresh_controls();notify_changed();return {1,true};
}

} // namespace paintman
