#include "eraser_options.hpp"
#include "stylos_width_field.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include "../preference_settings.hpp"
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <limits>
namespace paintman {
namespace {
int stored_int(PreferenceSettings& store,const QString& key,int fallback) {
    bool ok=false;const auto value=store.value(key,fallback).toLongLong(&ok);
    return ok?int(std::clamp<qlonglong>(value,std::numeric_limits<int>::min(),std::numeric_limits<int>::max())):fallback;
}
retas::EraserSettings read_profile(PreferenceSettings& store,int i){
    retas::EraserSettings set;
    const auto suffix="-"+QString::number(i);
    bool ok=false;const double mm=store.value("PenWidthMm"+suffix,set.width_mm).toDouble(&ok);
    if(ok&&std::isfinite(mm))set.width_mm=mm;
    set.width_px=stored_int(store,"PenWidthPx"+suffix,set.width_px);
    set.pressure_on=stored_int(store,"PressureOn"+suffix,0)!=0;
    set.sync_view_scale=stored_int(store,"SyncViewScale"+suffix,0)!=0;
    set.vector_eraser_type=stored_int(store,"VecEraserType"+suffix,0);
    set.pattern_raw=stored_int(store,"Pattern"+suffix,1);
    return set;
}

}
retas::EraserSettings current_stylos_eraser_settings(){
    PreferenceSettings store;store.beginGroup("Tool/EraserTool");
    return read_profile(store,stored_int(store,"CurrentSet",0)==1?1:0);
}
EraserOptions::EraserOptions(QWidget* parent):QWidget(parent) {
    setObjectName("eraser-options");use_mm_=PreferenceSettings{}.value("PrefInfo/UseMmForTool",0).toInt()!=0;
    auto* root=new QVBoxLayout(this);root->setContentsMargins(6,6,6,6);form_=new QFormLayout;root->addLayout(form_);
    profiles_box_=new QComboBox(this);profiles_box_->setObjectName("eraser-profile");
    profiles_box_->addItems({"1","2"});form_->addRow("橡皮设置组",profiles_box_);
    connect(profiles_box_,&QComboBox::currentIndexChanged,this,[this](int index){
        if(!stylos_||index<0||index>1||profile_==index)return;
        profile_=index;refresh();notify_changed();
    });
    units_=new QComboBox(this);units_->setObjectName("eraser-units");units_->addItems({"像素","毫米"});form_->addRow("工具单位",units_);
    width_px_=new QSpinBox(this);width_px_->setObjectName("eraser-width-px");width_px_->setRange(1,200);width_px_->setSuffix(" px");form_->addRow("橡皮擦直径",width_px_);
    width_mm_=new StylosWidthField(this);width_mm_->setObjectName("eraser-width-mm");width_mm_->setRange(0.1,20);width_mm_->setDecimals(1);width_mm_->setSingleStep(0.1);width_mm_->setSuffix(" mm");form_->addRow("橡皮擦直径",width_mm_);
    pressure_=new QCheckBox("笔压控制大小",this);pressure_->setObjectName("eraser-pressure");form_->addRow(pressure_);
    sync_=new QCheckBox("线宽随视图倍率同步",this);sync_->setObjectName("eraser-sync-view-scale");form_->addRow(sync_);
    pattern_=new QComboBox(this);pattern_->setObjectName("eraser-pattern");pattern_->addItem("圆形",1);pattern_->addItem("方形",0);form_->addRow("形状",pattern_);
    vector_type_=new QComboBox(this);vector_type_->setObjectName("eraser-vector-type");vector_type_->addItem("点擦除",0);vector_type_->addItem("修剪",2);vector_type_->addItem("整体擦除",1);form_->addRow("矢量擦除方式",vector_type_);root->addStretch();
    connect(units_,&QComboBox::currentIndexChanged,this,[this](int value){use_mm_=value==1;PreferenceSettings{}.setValue("PrefInfo/UseMmForTool",int(use_mm_));refresh();notify_changed();});
    connect(width_px_,&QSpinBox::valueChanged,this,[this](int value){current().width_px=value;notify_changed();});
    connect(width_mm_,&QDoubleSpinBox::valueChanged,this,[this](double value){current().width_mm=value;notify_changed();});
    connect(pressure_,&QCheckBox::toggled,this,[this](bool value){current().pressure_on=value;notify_changed();});
    connect(sync_,&QCheckBox::toggled,this,[this](bool value){current().sync_view_scale=value;notify_changed();});
    connect(pattern_,&QComboBox::currentIndexChanged,this,[this](int index){current().pattern_raw=pattern_->itemData(index).toInt();notify_changed();});
    connect(vector_type_,&QComboBox::currentIndexChanged,this,[this](int index){current().vector_eraser_type=vector_type_->itemData(index).toInt();notify_changed();});
    refresh();
}
EraserOptions::~EraserOptions(){if(active_)persist();}
void EraserOptions::load(){
    PreferenceSettings store;store.beginGroup("Tool/EraserTool");
    const int saved=stored_int(store,"CurrentSet",0);
    profile_=stylos_&&saved==1?1:0;
    for(int i=0;i<(stylos_?2:1);++i)profiles_[i]=read_profile(store,i);
}
void EraserOptions::persist() const {
    PreferenceSettings store;store.beginGroup("Tool/EraserTool");
    // PaintMan always uses set zero. Preserve a valid Stylos set-one choice
    // when moving between the two document types in the shared application.
    if(stylos_||stored_int(store,"CurrentSet",0)!=1)store.setValue("CurrentSet",profile_);
    for(int i=0;i<(stylos_?2:1);++i){
        const auto& set=profiles_[i];const auto suffix="-"+QString::number(i);
        store.setValue("PenWidthMm"+suffix,set.width_mm);store.setValue("PenWidthPx"+suffix,set.width_px);
        store.setValue("PressureOn"+suffix,int(set.pressure_on));store.setValue("SyncViewScale"+suffix,int(set.sync_view_scale));
        store.setValue("VecEraserType"+suffix,set.vector_eraser_type);store.setValue("Pattern"+suffix,set.pattern_raw);
    }
}
void EraserOptions::refresh(){
    const QSignalBlocker profile_blocker(profiles_box_);
    form_->setRowVisible(profiles_box_,stylos_);profiles_box_->setCurrentIndex(profile_);
    const QSignalBlocker u(units_),p(width_px_),m(width_mm_),pr(pressure_),s(sync_),pa(pattern_),v(vector_type_);
    units_->setCurrentIndex(use_mm_?1:0);width_px_->setValue(current().width_px);current().width_mm=width_mm_->bind(current().width_mm,active_&&use_mm_);
    form_->setRowVisible(width_px_,!use_mm_);form_->setRowVisible(width_mm_,use_mm_);
    pressure_->setChecked(current().pressure_on);sync_->setChecked(current().sync_view_scale);
    pattern_->setCurrentIndex(pattern_->findData(stylos_?int(current().pattern_raw==1):current().pattern_raw));vector_type_->setCurrentIndex(vector_type_->findData(current().vector_eraser_type));setEnabled(active_);
}
void EraserOptions::notify_changed(){const auto callback=changed;if(callback)callback();}
void EraserOptions::set_settings(const retas::EraserSettings& settings){current()=settings;refresh();}
void EraserOptions::set_active(bool active){if(active_==active)return;if(active)load();else persist();active_=active;refresh();}
void EraserOptions::set_stylos_mode(bool stylos){set_stylos_mode(stylos,width_field_platform);}
void EraserOptions::set_stylos_mode(bool stylos,retas::StylosInputPlatform platform){
    if(stylos_==stylos&&(!stylos||width_platform_==platform))return;
    if(active_)persist();
    stylos_=stylos;width_platform_=platform;profile_=0;
    width_mm_->configure(stylos,platform,1,.1,20);
    if(active_)load();
    refresh();
}
void EraserOptions::set_use_mm(bool value){if(use_mm_==value)return;use_mm_=value;refresh();}
EraserOptions::OptionState EraserOptions::option_state(std::uint32_t id) const {
    return active_&&(id==2501||id==2502||id==2504||id==2509||id==2513||id==2521||id==2522)?OptionState::Enabled:OptionState::Disabled;
}
EraserOptions::OptionResult EraserOptions::execute_option(std::uint32_t id){
    if(option_state(id)==OptionState::Disabled)return {};
    if(id==2501){
        if(!stylos_)return {1,false};
        profile_=1-profile_;refresh();notify_changed();return {1,true};
    }
    bool mutated=true;
    // Broker lowering is numeric, even where canonical names suggest another field.
    if(id==(stylos_?2509u:2502u))current().pressure_on=!current().pressure_on;
    else if(id==2504)current().vector_eraser_type=current().vector_eraser_type<=0?2:current().vector_eraser_type-1;
    else if(id==(stylos_?2513u:2509u))current().sync_view_scale=!current().sync_view_scale;
    else if(id==(stylos_?2502u:2513u))current().pattern_raw=(stylos_?current().pattern_raw==1:current().pattern_raw!=0)?0:1;
    else if(use_mm_){
        if(!std::isfinite(current().width_mm))return {};
        const double next=std::clamp(current().width_mm+(id==2521?0.1:-0.1),0.1,20.0);mutated=next!=current().width_mm;current().width_mm=next;
    }else{
        const int next=int(std::clamp<std::int64_t>(std::int64_t(current().width_px)+(id==2521?1:-1),1,200));mutated=next!=current().width_px;current().width_px=next;
    }
    if(mutated){refresh();notify_changed();}return {1,mutated};
}
EraserOptions::OptionResult EraserOptions::repeat_tool_shortcut(){return execute_option(2501);}
}
