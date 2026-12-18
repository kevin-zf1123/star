#include "select_rect_options.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include "../preference_settings.hpp"
#include <QSignalBlocker>
namespace paintman {
SelectRectOptions::SelectRectOptions(QWidget* parent):QWidget(parent){
    setObjectName("select-rect-options");PreferenceSettings s;s.beginGroup("Tool/SelectRectTool");
    const auto i=[&](const char* k,int d){return s.value(k,d).toInt();};
    settings_.create_type=i("CreateType",0);settings_.move_image=i("MoveImage",0);settings_.validation_mode=i("ShrinkType",0);
    settings_.expand_on=i("ExpandOn",0);settings_.expand_mm=s.value("ExpandDistMm",0.2).toDouble();settings_.expand_px=i("ExpandDistPx",2);
    settings_.shape_type=i("ShapeType",0);settings_.hv_rate_lock=i("HVRateLock",0);settings_.rate_width=s.value("RateWidth",1.0).toDouble();
    settings_.rate_height=s.value("RateHeight",1.0).toDouble();settings_.start_center=i("StartCenter",0);settings_.use_rotate=i("UseRotate",0);settings_.angle_lock=i("AngleLock",0);
    auto* layout=new QFormLayout(this);
    const auto combo=[&](const char* name,QStringList items,const char* label){auto* c=new QComboBox;c->setObjectName(name);c->addItems(items);layout->addRow(label,c);return c;};
    shape_=combo("select-rect-shape",{"矩形","椭圆"},"形状");combine_=combo("select-rect-combine",{"新建选择","添加","删除","交集"},"组合");
    validation_=combo("select-rect-validation",{"正常选择","收缩选择","内部选择","形状选择"},"选择类型");
    const auto toggle=[&](const char* name,const char* label){auto* c=new QCheckBox(label);c->setObjectName(name);layout->addRow(c);return c;};
    move_=toggle("select-rect-move-image","移动图像");ratio_=toggle("select-rect-ratio","固定比例");center_=toggle("select-rect-center","从中心开始");
    rotate_=toggle("select-rect-rotate","第二阶段旋转");angle_=toggle("select-rect-angle","锁定 45° 角度");
    const auto number=[&](const char* name,const char* label){auto* n=new QDoubleSpinBox;n->setObjectName(name);n->setRange(0.0001,100000);n->setDecimals(4);layout->addRow(label,n);return n;};
    width_=number("select-rect-rate-width","比例宽度");height_=number("select-rect-rate-height","比例高度");
    auto* note=new QLabel("拖动创建范围；启用旋转后移动鼠标并点击确认。Esc 取消。已有选区时 Shift 添加、Alt 删除、Shift+Alt 取交集。");note->setWordWrap(true);layout->addRow(note);
    connect(shape_,&QComboBox::currentIndexChanged,this,[this](int v){settings_.shape_type=v;publish();});
    connect(combine_,&QComboBox::currentIndexChanged,this,[this](int v){settings_.create_type=v;publish();});
    connect(validation_,&QComboBox::currentIndexChanged,this,[this](int v){settings_.validation_mode=v;publish();});
    const auto bind=[&](QCheckBox* c,std::int32_t retas::SelectRectSettings::*member){connect(c,&QCheckBox::toggled,this,[this,member](bool v){settings_.*member=v;publish();});};
    bind(move_,&retas::SelectRectSettings::move_image);bind(ratio_,&retas::SelectRectSettings::hv_rate_lock);bind(center_,&retas::SelectRectSettings::start_center);
    bind(rotate_,&retas::SelectRectSettings::use_rotate);bind(angle_,&retas::SelectRectSettings::angle_lock);
    connect(width_,&QDoubleSpinBox::valueChanged,this,[this](double v){settings_.rate_width=v;publish();});
    connect(height_,&QDoubleSpinBox::valueChanged,this,[this](double v){settings_.rate_height=v;publish();});refresh();
}
void SelectRectOptions::refresh(){
    const QSignalBlocker a(shape_),b(combine_),c(validation_),d(move_),e(ratio_),f(center_),g(rotate_),h(angle_),i(width_),j(height_);
    shape_->setCurrentIndex(settings_.shape_type);combine_->setCurrentIndex(settings_.create_type);validation_->setCurrentIndex(settings_.validation_mode);
    move_->setChecked(settings_.move_image);move_->setEnabled(settings_.create_type==0);ratio_->setChecked(settings_.hv_rate_lock);center_->setChecked(settings_.start_center);
    rotate_->setChecked(settings_.use_rotate);angle_->setChecked(settings_.angle_lock);angle_->setEnabled(settings_.use_rotate);width_->setValue(settings_.rate_width);height_->setValue(settings_.rate_height);
    width_->setEnabled(settings_.hv_rate_lock);height_->setEnabled(settings_.hv_rate_lock);
}
void SelectRectOptions::persist() const {
    PreferenceSettings s;s.beginGroup("Tool/SelectRectTool");
    s.setValue("CreateType",settings_.create_type);s.setValue("MoveImage",settings_.move_image);s.setValue("ShrinkType",settings_.validation_mode);
    s.setValue("ExpandOn",settings_.expand_on);s.setValue("ExpandDistMm",settings_.expand_mm);s.setValue("ExpandDistPx",settings_.expand_px);
    s.setValue("ShapeType",settings_.shape_type);s.setValue("HVRateLock",settings_.hv_rate_lock);s.setValue("RateWidth",settings_.rate_width);s.setValue("RateHeight",settings_.rate_height);
    s.setValue("StartCenter",settings_.start_center);s.setValue("UseRotate",settings_.use_rotate);s.setValue("AngleLock",settings_.angle_lock);
}
void SelectRectOptions::publish(){refresh();persist();if(changed)changed();}
void SelectRectOptions::set_settings(retas::SelectRectSettings s){settings_=s;refresh();persist();}
int SelectRectOptions::option_state(std::uint32_t id) const {return id==2502||id==2503||id==2514||id==2515||id==2516||id==2517?1:2;}
retas::CommandOutcome SelectRectOptions::execute_option(std::uint32_t id){
    if(option_state(id)!=1)return {};
    if(id==2502)settings_.shape_type=!settings_.shape_type;
    else if(id==2503){const auto next=std::int64_t(settings_.create_type)+1;settings_.create_type=next>3?0:std::int32_t(next);}
    else if(id==2514)settings_.angle_lock=!settings_.angle_lock;
    else if(id==2515)settings_.hv_rate_lock=!settings_.hv_rate_lock;
    else if(id==2516)settings_.start_center=!settings_.start_center;
    else settings_.move_image=!settings_.move_image;
    publish();return {true,true,{}};
}
}
