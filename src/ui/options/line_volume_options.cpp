#include "line_volume_options.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include "../preference_settings.hpp"
#include <QSignalBlocker>
#include <QSpinBox>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <limits>

namespace paintman {
namespace {
template<class Base> class NumericBox final : public Base {
    int big_ticks_;
    void step(bool up,bool large){
        const double tick=this->singleStep(),units=std::trunc(double(this->value())*(1.0/tick));
        const double next=large?(up?std::floor(units/big_ticks_)+1:std::ceil(units/big_ticks_)-1)*big_ticks_:units+(up?1:-1);
        this->setValue(decltype(this->value())(std::clamp(next*tick,double(this->minimum()),double(this->maximum()))));
    }
    void stepBy(int steps) override {
        const QPointer<NumericBox> alive(this);
        for(int i=0;i<std::abs(steps)&&alive;++i)step(steps>0,false);
    }
    void keyPressEvent(QKeyEvent* e) override {
        const auto k=e->key();
        if(k==Qt::Key_Up||k==Qt::Key_Down||k==Qt::Key_PageUp||k==Qt::Key_PageDown){
            const QPointer<NumericBox> alive(this);this->interpretText();if(alive)step(k==Qt::Key_Up||k==Qt::Key_PageUp,k==Qt::Key_PageUp||k==Qt::Key_PageDown);e->accept();return;
        }
        Base::keyPressEvent(e);
    }
    void wheelEvent(QWheelEvent* e) override {
        if(e->angleDelta().y()){const QPointer<NumericBox> alive(this);this->interpretText();if(alive)step(e->angleDelta().y()>0,e->modifiers()&Qt::ShiftModifier);e->accept();return;}
        Base::wheelEvent(e);
    }
public:
    explicit NumericBox(int big_ticks=10):big_ticks_(big_ticks){}
};
const std::array<const char*,3> names{"add","sub","const"};
}
LineVolumeOptions::LineVolumeOptions(QWidget* parent):QWidget(parent){
    setObjectName("line-volume-options");PreferenceSettings saved;use_mm_=saved.value("PrefInfo/UseMmForTool",0).toInt()!=0;
    saved.beginGroup("Tool/LineVolumeTool");
    const auto integer=[&](const char* key,int fallback){bool ok{};const auto value=saved.value(key,fallback).toLongLong(&ok);
        return ok?std::int32_t(std::clamp<qlonglong>(value,std::numeric_limits<std::int32_t>::min(),std::numeric_limits<std::int32_t>::max())):fallback;};
    const auto real=[&](const char* key,double fallback){bool ok{};const auto value=saved.value(key,fallback).toDouble(&ok);return ok?value:fallback;};
    auto& r=settings_.range;r.pen_type=integer("PenType",0);r.pen_width_mm=real("PenWidthMm",3);r.pen_width_px=integer("PenWidthPx",30);
    r.pressure_on=integer("PressureOn",0);r.sync_view_scale=integer("SyncViewScale",0);settings_.type=integer("Type",0);
    settings_.add_mm=real("AddMm",.1);settings_.add_px=integer("AddPx",1);settings_.sub_mm=real("SubMm",.1);settings_.sub_px=integer("SubPx",1);
    settings_.mult=real("Mult",1.2);settings_.div=real("Div",.8);settings_.const_mm=real("ConstMm",.5);settings_.const_px=integer("ConstPx",5);settings_.whole_line=integer("WholeLine",0);
    auto* form=new QFormLayout(this);
    range_=new QComboBox;range_->setObjectName("line-volume-form");range_->addItems({"自由笔","矩形范围","多边形范围","套索范围"});form->addRow("作用范围",range_);
    units_=new QComboBox;units_->setObjectName("line-volume-units");units_->addItems({"像素","毫米"});form->addRow("工具尺寸单位",units_);
    width_px_=new NumericBox<QSpinBox>;width_px_->setObjectName("line-volume-width-px");width_px_->setRange(1,200);width_px_->setSuffix(" px");form->addRow("范围宽度",width_px_);
    width_mm_=new NumericBox<StylosWidthField>;width_mm_->setObjectName("line-volume-width-mm");width_mm_->setRange(.1,20);width_mm_->setDecimals(1);width_mm_->setSingleStep(.1);width_mm_->setSuffix(" mm");form->addRow("范围宽度",width_mm_);
    pressure_=new QCheckBox("笔压控制范围宽度");pressure_->setObjectName("line-volume-pressure");form->addRow(pressure_);
    sync_=new QCheckBox("范围宽度随视图倍率同步");sync_->setObjectName("line-volume-sync");form->addRow(sync_);
    type_=new QComboBox;type_->setObjectName("line-volume-type");type_->addItems({"增粗","减细","按倍数增粗","按倍数减细","固定线宽"});form->addRow("调整方式",type_);
    const std::array<QString,3> labels{"增加线宽","减少线宽","固定线宽"};
    for(int i=0;i<3;++i){
        auto* px=amount_px_[i]=new NumericBox<QSpinBox>(5);px->setObjectName(QString("line-volume-%1-px").arg(names[i]));px->setRange(1,i==2?100:20);px->setSuffix(" px");form->addRow(labels[i],px);
        auto* mm=amount_mm_[i]=new NumericBox<StylosWidthField>(5);mm->setObjectName(QString("line-volume-%1-mm").arg(names[i]));mm->setRange(i==2?.1:.01,i==2?10:2);mm->setDecimals(i==2?1:2);mm->setSingleStep(.1);mm->setSuffix(" mm");form->addRow(labels[i],mm);
        connect(px,&QSpinBox::valueChanged,this,[this,i](int n){(i==0?settings_.add_px:i==1?settings_.sub_px:settings_.const_px)=n;publish();});
        connect(mm,&QDoubleSpinBox::valueChanged,this,[this,i](double n){(i==0?settings_.add_mm:i==1?settings_.sub_mm:settings_.const_mm)=n;publish();});
    }
    mult_=new NumericBox<StylosWidthField>(5);mult_->setObjectName("line-volume-mult");mult_->setRange(1,5);mult_->setDecimals(2);mult_->setSingleStep(.1);form->addRow("增粗倍数",mult_);
    div_=new NumericBox<StylosWidthField>(5);div_->setObjectName("line-volume-div");div_->setRange(.1,1);div_->setDecimals(2);div_->setSingleStep(.1);form->addRow("减细倍数",div_);
    whole_=new QCheckBox("整条矢量线");whole_->setObjectName("line-volume-whole-line");form->addRow(whole_);
    note_=new QLabel;note_->setObjectName("line-volume-note");note_->setWordWrap(true);form->addRow(note_);
    auto* defaults=new QPushButton("恢复线宽默认设置");defaults->setObjectName("line-volume-defaults");form->addRow(defaults);
    connect(range_,&QComboBox::currentIndexChanged,this,[this](int n){if(n>=0){settings_.range.pen_type=n;refresh_controls();publish();}});
    connect(type_,&QComboBox::currentIndexChanged,this,[this](int n){if(n>=0){settings_.type=n;refresh_controls();publish();}});
    connect(units_,&QComboBox::currentIndexChanged,this,[this](int n){const bool enabled=n==1;PreferenceSettings().setValue("PrefInfo/UseMmForTool",int(enabled));const auto notify=units_changed;const QPointer alive(this);set_use_mm(enabled);if(alive&&notify)notify(enabled);});
    connect(width_px_,&QSpinBox::valueChanged,this,[this](int n){settings_.range.pen_width_px=n;publish();});
    connect(width_mm_,&QDoubleSpinBox::valueChanged,this,[this](double n){settings_.range.pen_width_mm=n;publish();});
    connect(pressure_,&QCheckBox::toggled,this,[this](bool b){settings_.range.pressure_on=b;publish();});
    connect(sync_,&QCheckBox::toggled,this,[this](bool b){settings_.range.sync_view_scale=b;publish();});
    connect(mult_,&QDoubleSpinBox::valueChanged,this,[this](double n){settings_.mult=n;publish();});
    connect(div_,&QDoubleSpinBox::valueChanged,this,[this](double n){settings_.div=n;publish();});
    connect(whole_,&QCheckBox::toggled,this,[this](bool b){settings_.whole_line=b;publish();});
    connect(defaults,&QPushButton::clicked,this,[this]{set_settings({});const auto notify=changed;if(notify)notify();});
    refresh_controls();
}
void LineVolumeOptions::refresh_controls(){
    const QSignalBlocker a(range_),b(units_),c(type_),d(width_px_),e(width_mm_),f(pressure_),g(sync_),h(mult_),i(div_),j(whole_);
    const auto& r=settings_.range;range_->setCurrentIndex(r.pen_type>=0&&r.pen_type<=3?r.pen_type:-1);units_->setCurrentIndex(use_mm_?1:0);type_->setCurrentIndex(settings_.type>=0&&settings_.type<=4?settings_.type:-1);
    width_px_->setValue(r.pen_width_px);width_mm_->setValue(std::isfinite(r.pen_width_mm)?r.pen_width_mm:3);pressure_->setChecked(r.pressure_on!=0);sync_->setChecked(r.sync_view_scale!=0);
    width_px_->setEnabled(r.pen_type==0);width_mm_->setEnabled(r.pen_type==0);pressure_->setEnabled(r.pen_type==0);sync_->setEnabled(r.pen_type==0);
    auto* form=static_cast<QFormLayout*>(layout());form->setRowVisible(width_px_,!use_mm_);form->setRowVisible(width_mm_,use_mm_);
    const std::array<int,3> pixels{settings_.add_px,settings_.sub_px,settings_.const_px};const std::array<double,3> mm{settings_.add_mm,settings_.sub_mm,settings_.const_mm};
    for(int n=0;n<3;++n){const QSignalBlocker x(amount_px_[n]),y(amount_mm_[n]);amount_px_[n]->setValue(pixels[n]);amount_mm_[n]->setValue(std::isfinite(mm[n])?mm[n]:(n==2?.5:.1));
        const bool selected=settings_.type==(n==2?4:n);amount_px_[n]->setEnabled(selected);amount_mm_[n]->setEnabled(selected);form->setRowVisible(amount_px_[n],!use_mm_);form->setRowVisible(amount_mm_[n],use_mm_);}
    mult_->setValue(std::isfinite(settings_.mult)?settings_.mult:1.2);div_->setValue(std::isfinite(settings_.div)?settings_.div:.8);mult_->setEnabled(settings_.type==2);div_->setEnabled(settings_.type==3);whole_->setChecked(settings_.whole_line!=0);
    const std::array<QString,4> notes{"划过范围，松笔时调整线宽。Esc 取消。","拖出矩形范围，松开时调整线宽。Esc 取消。","逐点围住范围；双击、Enter 或点击首点附近完成。Esc／右键撤回末点。","按住围住范围，松笔时完成。Esc／右键撤回末点。"};
    QString instruction=r.pen_type>=0&&r.pen_type<4?notes[r.pen_type]:QString("范围模式无效，请重新选择。");
    if(stylos_active_&&r.pen_type==0)instruction="划过范围，松笔时调整线宽。";
    if(stylos_active_&&r.pen_type==1)instruction="拖出矩形范围，松开时调整线宽。";
    if(stylos_active_&&r.pen_type==2)instruction="逐点围住范围。松开鼠标后，Esc 或右键撤回末点，Enter、双击或点击首点附近完成。";
    if(stylos_active_&&r.pen_type==3)instruction="按住鼠标围出范围，松开时调整线宽。";
    note_->setText(instruction+" 光栅目标支持增粗和减细；整条线选项用于矢量目标。");
}
void LineVolumeOptions::persist() const {
    PreferenceSettings saved;saved.beginGroup("Tool/LineVolumeTool");const auto& r=settings_.range;
    saved.setValue("PenType",r.pen_type);saved.setValue("PenWidthMm",r.pen_width_mm);saved.setValue("PenWidthPx",r.pen_width_px);saved.setValue("PressureOn",r.pressure_on);saved.setValue("SyncViewScale",r.sync_view_scale);
    saved.setValue("Type",settings_.type);saved.setValue("AddMm",settings_.add_mm);saved.setValue("AddPx",settings_.add_px);saved.setValue("SubMm",settings_.sub_mm);saved.setValue("SubPx",settings_.sub_px);
    saved.setValue("Mult",settings_.mult);saved.setValue("Div",settings_.div);saved.setValue("ConstMm",settings_.const_mm);saved.setValue("ConstPx",settings_.const_px);saved.setValue("WholeLine",settings_.whole_line);
}
void LineVolumeOptions::publish(){persist();const auto notify=changed;if(notify)notify();}
void LineVolumeOptions::set_settings(retas::LineVolumeSettings s){settings_=s;refresh_controls();if(stylos_active_)bind_fields();persist();}
void LineVolumeOptions::set_use_mm(bool enabled){if(use_mm_==enabled)return;use_mm_=enabled;refresh_controls();if(stylos_active_&&bind_fields())publish();}
bool LineVolumeOptions::bind_fields(){
    bool updated=width_mm_->bind_setting(settings_.range.pen_width_mm,use_mm_);
    std::array<double*,3> sizes{&settings_.add_mm,&settings_.sub_mm,&settings_.const_mm};
    for(std::size_t i=0;i<sizes.size();++i)updated|=amount_mm_[i]->bind_setting(*sizes[i],use_mm_);
    updated|=mult_->bind_setting(settings_.mult,true);
    updated|=div_->bind_setting(settings_.div,true);
    return updated;
}
bool LineVolumeOptions::set_stylos_active(bool active,retas::StylosInputPlatform platform){
    if(active==stylos_active_&&(!active||platform==platform_))return false;
    stylos_active_=active;platform_=platform;
    width_mm_->configure(active,platform,1,.1,20);
    for(auto* field:{amount_mm_[0],amount_mm_[1],amount_mm_[2],mult_,div_}){
        const int digits=field==amount_mm_[2]?1:2;
        field->configure(active,platform,digits,field->minimum(),field->maximum());
        field->setSingleStep(.1);
    }
    refresh_controls();
    if(active&&bind_fields()){publish();return true;}
    return false;
}
int LineVolumeOptions::option_state(std::uint32_t id) const {
    switch(id){case 2502:case 2509:case 2513:case 2521:case 2522:return 1;default:return 2;}
}
retas::CommandOutcome LineVolumeOptions::execute_option(std::uint32_t id){
    if(option_state(id)!=1)return {};auto& r=settings_.range;bool applied=true;
    if(id==2502){const auto next=std::int64_t(r.pen_type)+1;r.pen_type=next>3?0:std::int32_t(next);}
    else if(id==2509)r.pressure_on=!r.pressure_on;else if(id==2513)r.sync_view_scale=!r.sync_view_scale;
    else if(use_mm_){if(!std::isfinite(r.pen_width_mm))return {true,false,{}};const auto next=std::clamp(r.pen_width_mm+(id==2521?.1:-.1),.1,20.0);applied=next!=r.pen_width_mm;r.pen_width_mm=next;}
    else{const auto next=std::int32_t(std::clamp<std::int64_t>(std::int64_t(r.pen_width_px)+(id==2521?1:-1),1,200));applied=next!=r.pen_width_px;r.pen_width_px=next;}
    if(applied){refresh_controls();publish();}return {true,applied,{}};
}
}
