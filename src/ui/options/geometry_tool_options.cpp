#include "geometry_tool_options.hpp"
#include "stylos_width_field.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QPushButton>
#include "../preference_settings.hpp"
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <limits>
namespace paintman {
GeometryToolOptions::GeometryToolOptions(QWidget* parent):QWidget(parent){
    setObjectName("geometry-tool-options");use_mm_=PreferenceSettings().value("PrefInfo/UseMmForTool",0).toInt()!=0;
    auto* root=new QVBoxLayout(this);units_=new QComboBox;units_->setObjectName("geometry-units");units_->addItems({"像素","毫米"});root->addWidget(units_);
    connect(units_,&QComboBox::currentIndexChanged,this,[this](int n){use_mm_=n==1;PreferenceSettings().setValue("PrefInfo/UseMmForTool",int(use_mm_));refresh();const auto callback=units_changed;if(callback)callback(use_mm_);});
    line_page_=new QWidget;shape_page_=new QWidget;root->addWidget(line_page_);root->addWidget(shape_page_);root->addStretch();
    auto* line_form=new QFormLayout(line_page_);auto* shape_form=new QFormLayout(shape_page_);
    const auto boolean=[&](QFormLayout* form,const QString& group,const char* key,const char* label,std::int32_t& value,bool paintman_only=false){
        const QString path=group+'/'+key;value=PreferenceSettings().value(path,value).toInt();auto* box=new QCheckBox(label);box->setObjectName("geometry-"+QString(key)+(group.endsWith("LineTool")?"-line":"-shape"));form->addRow(box);
        fields_.push_back({box,[box,&value]{box->setChecked(value!=0);},[this,path,&value,paintman_only]{if(!paintman_only||!stylos_)PreferenceSettings().setValue(path,value);}});
        connect(box,&QCheckBox::toggled,this,[this,&value](bool enabled){value=enabled;publish();});return box;
    };
    const auto integer=[&](QFormLayout* form,const QString& group,const char* key,const char* label,std::int32_t& value,int low,int high){
        const QString path=group+'/'+key;value=PreferenceSettings().value(path,value).toInt();auto* box=new QSpinBox;box->setObjectName("geometry-"+QString(key)+(group.endsWith("LineTool")?"-line":"-shape"));box->setRange(low,high);form->addRow(label,box);
        fields_.push_back({box,[box,&value]{box->setValue(value);},[path,&value]{PreferenceSettings().setValue(path,value);}});
        connect(box,&QSpinBox::valueChanged,this,[this,&value](int n){value=n;publish();});return box;
    };
    const auto real=[&](QFormLayout* form,const QString& group,const char* key,const char* label,double& value,double low,double high,int decimals){
        const QString path=group+'/'+key;bool ok{};const double loaded=PreferenceSettings().value(path,value).toDouble(&ok);if(ok&&std::isfinite(loaded))value=loaded;
        auto* box=new QDoubleSpinBox;box->setObjectName("geometry-"+QString(key)+(group.endsWith("LineTool")?"-line":"-shape"));box->setRange(low,high);box->setDecimals(decimals);box->setSingleStep(decimals==1?0.1:1);form->addRow(label,box);
        fields_.push_back({box,[box,&value]{box->setValue(value);},[path,&value]{PreferenceSettings().setValue(path,value);}});
        connect(box,&QDoubleSpinBox::valueChanged,this,[this,&value](double n){value=n;publish();});return box;
    };
    const QString line="Tool/LineTool",shape="Tool/ShapeTool";
    const auto line_metric=[this,line_form,line](const char* key,const char* label,double& value,double low,double high){
        const QString path=line+'/'+key;bool ok=false;
        const double loaded=PreferenceSettings().value(path,value).toDouble(&ok);
        if(ok&&std::isfinite(loaded))value=loaded;
        auto* box=new StylosWidthField;box->setObjectName("geometry-"+QString(key)+"-line");
        box->configure(false,width_platform_,1,low,high);line_form->addRow(label,box);mm_fields_.push_back(box);
        fields_.push_back({box,[this,box,path,&value]{
            const bool active=use_mm_&&(active_tool_=="LINE"||active_tool_=="CURV");
            if(box->bind_setting(value,active))PreferenceSettings().setValue(path,value);
        },[path,&value]{PreferenceSettings().setValue(path,value);}});
        connect(box,&QDoubleSpinBox::valueChanged,this,[this,path,&value](double next){
            value=next;
            if(!stylos_){publish();return;}
            PreferenceSettings().setValue(path,value);
            const auto notify=changed;if(notify)notify();
        });
        return box;
    };
    line_width_mm_=line_metric("PenWidthMm","线宽 (mm)",line_.pen_width_mm,.1,10);
    px_fields_.push_back(integer(line_form,line,"PenWidthPx","线宽 (px)",line_.pen_width_px,1,100));
    line_in_=boolean(line_form,line,"InOn","入锋",line_.in_on);in_mm_=line_metric("InLengthMm","入锋长度 (mm)",line_.in_length_mm,0,200);in_px_=integer(line_form,line,"InLengthPx","入锋长度 (px)",line_.in_length_px,1,2000);
    line_out_=boolean(line_form,line,"OutOn","出锋",line_.out_on);out_mm_=line_metric("OutLengthMm","出锋长度 (mm)",line_.out_length_mm,0,200);out_px_=integer(line_form,line,"OutLengthPx","出锋长度 (px)",line_.out_length_px,1,2000);
    px_fields_.insert(px_fields_.end(),{in_px_,out_px_});
    line_magnet_=boolean(line_form,line,"MagnetOn","磁吸",line_.magnet_on);line_power_=integer(line_form,line,"MagnetPower","磁吸强度",line_.magnet_power,1,3);
    boolean(line_form,line,"AngleLock","锁定 45° 角度",line_.angle_lock);line_pattern_=boolean(line_form,line,"PatternRect","方形笔尖",line_.pattern_rect,true);
    // Type3 is retained as a numeric provider value; the public form command
    // cycles the three visible rectangle/ellipse/polygon choices.
    shape_.shape_type=PreferenceSettings().value(shape+"/ShapeType",shape_.shape_type).toInt();auto* shape_type=new QComboBox;shape_type->setObjectName("geometry-ShapeType-shape");shape_type->addItems({"矩形","椭圆","多边形"});shape_form->addRow("形状",shape_type);
    fields_.push_back({shape_type,[this,shape_type]{shape_type->setCurrentIndex(shape_.shape_type);},[this,shape]{PreferenceSettings().setValue(shape+"/ShapeType",shape_.shape_type);}});
    connect(shape_type,&QComboBox::currentIndexChanged,this,[this](int n){if(n>=0){shape_.shape_type=n;publish();}});
    polygon_=integer(shape_form,shape,"PolygonPoints","多边形顶点数",shape_.polygon_points,3,32);
    outline_=boolean(shape_form,shape,"CreateLine","绘制轮廓",shape_.create_line);
    shape_width_mm_=real(shape_form,shape,"PenWidthMm","线宽 (mm)",shape_.pen_width_mm,.1,10,1);shape_width_px_=integer(shape_form,shape,"PenWidthPx","线宽 (px)",shape_.pen_width_px,1,100);
    mm_fields_.push_back(shape_width_mm_);px_fields_.push_back(shape_width_px_);
    fill_=boolean(shape_form,shape,"CreateFill","填充内部",shape_.create_fill);
    const auto color=[&](const char* key,const char* label,std::uint64_t& value){
        const QString path=shape+'/'+key;value=PreferenceSettings().value(path,qulonglong(value)).toULongLong();auto* button=new QPushButton(label);button->setObjectName("geometry-"+QString(key)+"-shape");shape_form->addRow(button);
        fields_.push_back({button,[button,&value]{button->setStyleSheet(QString("background-color: #%1%2%3").arg((value>>8)&255,2,16,QChar('0')).arg((value>>24)&255,2,16,QChar('0')).arg((value>>40)&255,2,16,QChar('0')));},[path,&value]{PreferenceSettings().setValue(path,qulonglong(value));}});
        button->setToolTip("复制当前绘图色");
        connect(button,&QPushButton::clicked,this,[this,&value]{if(value!=foreground_){value=foreground_;publish();}});return button;
    };
    pen_color_=color("PenColor","轮廓颜色",shape_.pen_color);fill_color_=color("FillColor","填充颜色",shape_.fill_color);
    shape_magnet_=boolean(shape_form,shape,"MagnetOn","磁吸",shape_.magnet_on);shape_power_=integer(shape_form,shape,"MagnetPower","磁吸强度",shape_.magnet_power,1,3);
    shape_ratio_=boolean(shape_form,shape,"HVRateLock","固定比例",shape_.hv_rate_lock);ratio_width_=real(shape_form,shape,"RateWidth","比例宽度",shape_.rate_width,.1,20,1);ratio_height_=real(shape_form,shape,"RateHeight","比例高度",shape_.rate_height,.1,20,1);
    shape_center_=boolean(shape_form,shape,"StartCenter","从中心开始",shape_.start_center);shape_rotate_=boolean(shape_form,shape,"UseRotate","第二阶段旋转",shape_.use_rotate);shape_angle_=boolean(shape_form,shape,"AngleLock","锁定 45° 角度",shape_.angle_lock);refresh();
}
void GeometryToolOptions::refresh(){
    const QSignalBlocker units_block(units_);units_->setCurrentIndex(use_mm_?1:0);
    for(const auto& field:fields_){const QSignalBlocker block(field.widget);field.refresh();}
    line_page_->setVisible(active_tool_=="LINE"||active_tool_=="CURV");shape_page_->setVisible(active_tool_=="SHAP");
    for(auto* field:mm_fields_)static_cast<QFormLayout*>(field->parentWidget()->layout())->setRowVisible(field,use_mm_);
    for(auto* field:px_fields_)static_cast<QFormLayout*>(field->parentWidget()->layout())->setRowVisible(field,!use_mm_);
    static_cast<QFormLayout*>(line_page_->layout())->setRowVisible(line_pattern_,!stylos_);
    const bool round_tip=stylos_||!line_.pattern_rect;
    line_in_->setEnabled(round_tip);line_out_->setEnabled(round_tip);line_magnet_->setEnabled(round_tip);
    in_mm_->setEnabled(round_tip&&line_.in_on);in_px_->setEnabled(round_tip&&line_.in_on);out_mm_->setEnabled(round_tip&&line_.out_on);out_px_->setEnabled(round_tip&&line_.out_on);line_power_->setEnabled(round_tip&&line_.magnet_on);
    const bool hidden=shape_.shape_type==3;
    polygon_->setEnabled(!hidden&&shape_.shape_type==2);
    for(auto* field:{outline_,fill_,shape_magnet_,shape_ratio_,shape_center_,shape_rotate_})field->setEnabled(!hidden);
    pen_color_->setEnabled(!hidden&&shape_.create_line);fill_color_->setEnabled(!hidden&&shape_.create_fill);
    shape_width_mm_->setEnabled(hidden||shape_.create_line);shape_width_px_->setEnabled(hidden||shape_.create_line);
    shape_power_->setEnabled(!hidden&&shape_.magnet_on);shape_angle_->setEnabled(!hidden&&shape_.use_rotate);ratio_width_->setEnabled(!hidden&&shape_.hv_rate_lock);ratio_height_->setEnabled(!hidden&&shape_.hv_rate_lock);
}
void GeometryToolOptions::publish(){refresh();for(const auto& field:fields_)field.save();const auto callback=changed;if(callback)callback();}
retas::LineToolSettings GeometryToolOptions::line_settings() const {
    auto settings=line_;if(stylos_)settings.pattern_rect=0;return settings;
}
void GeometryToolOptions::set_line_settings(const retas::LineToolSettings& value){
    const auto paintman_pattern=line_.pattern_rect;line_=value;if(stylos_)line_.pattern_rect=paintman_pattern;
    refresh();for(const auto& field:fields_)field.save();
}
void GeometryToolOptions::set_shape_settings(const retas::ShapeToolSettings& value){shape_=value;refresh();for(const auto& field:fields_)field.save();}
void GeometryToolOptions::set_stylos_mode(bool enabled){set_stylos_mode(enabled,width_field_platform);}
void GeometryToolOptions::set_stylos_mode(bool enabled,retas::StylosInputPlatform platform){
    if(enabled==stylos_&&(!enabled||platform==width_platform_))return;
    stylos_=enabled;width_platform_=platform;
    line_width_mm_->configure(enabled,platform,enabled?2:1,enabled?.01:.1,10);
    for(auto* field:{in_mm_,out_mm_})field->configure(enabled,platform,1,0,200);
    refresh();
}
void GeometryToolOptions::set_active_tool(const QString& tag){active_tool_=tag;refresh();}
void GeometryToolOptions::set_use_mm(bool value){if(use_mm_==value)return;use_mm_=value;refresh();}
void GeometryToolOptions::set_foreground(retas::Pixel color){
    foreground_=std::uint64_t(color.r)|(std::uint64_t(color.g)<<16)|(std::uint64_t(color.b)<<32)|(std::uint64_t(color.a)<<48);
    //722A30 receives the current-color notification only for the active
    // Shape option dialog. A single enabled output follows the primary color.
    if(active_tool_!="SHAP"||bool(shape_.create_line)==bool(shape_.create_fill))return;
    auto& value=shape_.create_line?shape_.pen_color:shape_.fill_color;
    if(value==foreground_)return;
    value=foreground_;publish();
}
int GeometryToolOptions::option_state(std::uint32_t id)const{
    if(active_tool_=="LINE"||active_tool_=="CURV")return id==2505||id==2506||id==2508||id==2514||id==2521||id==2522?1:2;
    if(active_tool_=="SHAP")return id==2502||id==2508||id==2514||id==2515||id==2516||id==2521||id==2522?1:2;
    return 2;
}
retas::CommandOutcome GeometryToolOptions::execute_option(std::uint32_t id){
    if(option_state(id)!=1)return {};const bool shape=active_tool_=="SHAP";
    if(id==2505)line_.in_on=!line_.in_on;else if(id==2506)line_.out_on=!line_.out_on;
    else if(id==2502){const auto next=std::int64_t(shape_.shape_type)+1;shape_.shape_type=next>2?0:std::int32_t(next);}
    else if(id==2508){auto& value=shape?shape_.magnet_on:line_.magnet_on;value=!value;}
    else if(id==2514){auto& value=shape?shape_.angle_lock:line_.angle_lock;value=!value;}
    else if(id==2515)shape_.hv_rate_lock=!shape_.hv_rate_lock;else if(id==2516)shape_.start_center=!shape_.start_center;
    else if(use_mm_){auto& value=shape?shape_.pen_width_mm:line_.pen_width_mm;if(!std::isfinite(value))return {true,false,{}};const double step=stylos_&&!shape?.01:.1;const auto next=std::clamp(value+(id==2521?step:-step),step,10.0);if(next==value)return {true,false,{}};value=next;}
    else{auto& value=shape?shape_.pen_width_px:line_.pen_width_px;const auto next=int(std::clamp<std::int64_t>(std::int64_t(value)+(id==2521?1:-1),1,100));if(next==value)return {true,false,{}};value=next;}
    publish();return {true,true,{}};
}
}
