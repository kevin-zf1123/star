#include "select_trace_options.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include "../preference_settings.hpp"
#include <QSignalBlocker>
#include <QSpinBox>
#include <algorithm>
#include <cmath>
#include <limits>
namespace paintman {
namespace {
std::int32_t stored_int(PreferenceSettings& store,const char* key,std::int32_t fallback){
    bool ok{};const auto value=store.value(QLatin1String(key),fallback).toLongLong(&ok);
    return ok?std::int32_t(std::clamp<qlonglong>(value,INT32_MIN,INT32_MAX)):fallback;
}
double stored_double(PreferenceSettings& store,const char* key,double fallback){
    bool ok{};const auto value=store.value(QLatin1String(key),fallback).toDouble(&ok);return ok&&std::isfinite(value)?value:fallback;
}
}
SelectTraceOptions::SelectTraceOptions(QWidget* parent):QWidget(parent){
    setObjectName("select-trace-options");use_mm_=PreferenceSettings{}.value("PrefInfo/UseMmForTool",0).toInt()!=0;form_=new QFormLayout(this);
    units_=new QComboBox(this);units_->setObjectName("select-trace-units");units_->addItems({"像素","毫米"});form_->addRow("工具单位",units_);
    width_px_=new QSpinBox(this);width_px_->setObjectName("select-trace-width-px");width_px_->setRange(1,200);width_px_->setSuffix(" px");form_->addRow("描边直径",width_px_);
    width_mm_=new QDoubleSpinBox(this);width_mm_->setObjectName("select-trace-width-mm");width_mm_->setRange(0.1,20);width_mm_->setDecimals(1);width_mm_->setSingleStep(0.1);width_mm_->setSuffix(" mm");form_->addRow("描边直径",width_mm_);
    pressure_=new QCheckBox("笔压控制大小",this);pressure_->setObjectName("select-trace-pressure");form_->addRow(pressure_);
    sync_=new QCheckBox("线宽随视图倍率同步",this);sync_->setObjectName("select-trace-sync-view-scale");form_->addRow(sync_);
    pattern_=new QComboBox(this);pattern_->setObjectName("select-trace-pattern");pattern_->addItem("圆形",1);pattern_->addItem("方形",0);form_->addRow("形状",pattern_);
    combine_=new QComboBox(this);combine_->setObjectName("select-trace-combine");combine_->addItems({"新建选择","添加到当前选择","从当前选择删除","在当前选择中选择"});form_->addRow("组合方式",combine_);
    validation_=new QComboBox(this);validation_->setObjectName("select-trace-validation");validation_->addItems({"正常选择","收缩选择","内部选择","形状选择"});form_->addRow("选择类型",validation_);
    move_image_=new QCheckBox("移动图像",this);move_image_->setObjectName("select-trace-move-image");form_->addRow(move_image_);
    connect(units_,&QComboBox::currentIndexChanged,this,[this](int value){use_mm_=value==1;PreferenceSettings{}.setValue("PrefInfo/UseMmForTool",int(use_mm_));refresh();publish();});
    connect(width_px_,&QSpinBox::valueChanged,this,[this](int value){settings_.width_px=value;publish();});
    connect(width_mm_,&QDoubleSpinBox::valueChanged,this,[this](double value){settings_.width_mm=value;publish();});
    connect(pressure_,&QCheckBox::toggled,this,[this](bool value){settings_.pressure_on=value;publish();});
    connect(sync_,&QCheckBox::toggled,this,[this](bool value){settings_.sync_view_scale=value;publish();});
    connect(pattern_,&QComboBox::currentIndexChanged,this,[this](int index){if(index>=0){settings_.pattern_raw=pattern_->itemData(index).toInt();publish();}});
    connect(combine_,&QComboBox::currentIndexChanged,this,[this](int value){if(value>=0){settings_.create_type=value;refresh();publish();}});
    connect(validation_,&QComboBox::currentIndexChanged,this,[this](int value){if(value>=0){settings_.validation_mode=value;publish();}});
    connect(move_image_,&QCheckBox::toggled,this,[this](bool value){settings_.move_image=value;publish();});refresh();
}
SelectTraceOptions::~SelectTraceOptions(){if(active_)persist();}
void SelectTraceOptions::load(){
    PreferenceSettings store;store.beginGroup("Tool/SelectTraceTool");
    settings_.width_mm=stored_double(store,"PenWidthMm",settings_.width_mm);settings_.width_px=stored_int(store,"PenWidthPx",settings_.width_px);
    settings_.pressure_on=stored_int(store,"PressureOn",settings_.pressure_on)!=0;settings_.sync_view_scale=stored_int(store,"SyncViewScale",settings_.sync_view_scale)!=0;settings_.pattern_raw=stored_int(store,"Pattern",settings_.pattern_raw);
}
void SelectTraceOptions::persist() const{
    PreferenceSettings store;store.beginGroup("Tool/SelectTraceTool");
    store.setValue("PenWidthMm",settings_.width_mm);store.setValue("PenWidthPx",settings_.width_px);store.setValue("PressureOn",int(settings_.pressure_on));store.setValue("SyncViewScale",int(settings_.sync_view_scale));store.setValue("Pattern",settings_.pattern_raw);
}

void SelectTraceOptions::refresh(){
    const QSignalBlocker a(units_),b(width_px_),c(width_mm_),d(pressure_),e(sync_),f(pattern_),g(combine_),h(validation_),i(move_image_);
    units_->setCurrentIndex(use_mm_?1:0);width_px_->setValue(settings_.width_px);width_mm_->setValue(settings_.width_mm);form_->setRowVisible(width_px_,!use_mm_);form_->setRowVisible(width_mm_,use_mm_);
    pressure_->setChecked(settings_.pressure_on);sync_->setChecked(settings_.sync_view_scale);pattern_->setCurrentIndex(pattern_->findData(settings_.pattern_raw));
    combine_->setCurrentIndex(settings_.create_type>=0&&settings_.create_type<combine_->count()?settings_.create_type:-1);
    validation_->setCurrentIndex(settings_.validation_mode>=0&&settings_.validation_mode<4?settings_.validation_mode:-1);move_image_->setChecked(settings_.move_image!=0);move_image_->setEnabled(settings_.create_type==0);setEnabled(active_);
}
void SelectTraceOptions::publish(){const auto callback=changed;if(callback)callback();}
void SelectTraceOptions::set_settings(const retas::SelectTraceSettings& settings){settings_=settings;refresh();}
void SelectTraceOptions::set_active(bool value){if(active_==value)return;if(value)load();else persist();active_=value;refresh();}
void SelectTraceOptions::set_use_mm(bool value){use_mm_=value;refresh();}
int SelectTraceOptions::option_state(std::uint32_t id) const{return active_&&(id==2502||id==2503||id==2509||id==2513||id==2517||id==2521||id==2522)?1:2;}
retas::CommandOutcome SelectTraceOptions::execute_option(std::uint32_t id){
    if(option_state(id)!=1)return {};
    bool applied=true;
    if(id==2502)settings_.pattern_raw=!settings_.pattern_raw;
    else if(id==2503){const auto next=std::int64_t(settings_.create_type)+1;settings_.create_type=next>3?0:std::int32_t(next);}
    else if(id==2509)settings_.pressure_on=!settings_.pressure_on;
    else if(id==2513)settings_.sync_view_scale=!settings_.sync_view_scale;
    else if(id==2517)settings_.move_image=!settings_.move_image;
    else if(use_mm_){if(!std::isfinite(settings_.width_mm))return {true,false,"Invalid trace width"};const auto next=std::clamp(settings_.width_mm+(id==2521?0.1:-0.1),0.1,20.0);applied=next!=settings_.width_mm;settings_.width_mm=next;}
    else{const auto next=int(std::clamp<std::int64_t>(std::int64_t(settings_.width_px)+(id==2521?1:-1),1,200));applied=next!=settings_.width_px;settings_.width_px=next;}
    if(applied){refresh();publish();}return {true,applied,{}};
}
}
