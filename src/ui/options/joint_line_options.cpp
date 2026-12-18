#include "joint_line_options.hpp"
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
        const auto next=large?(up?std::floor(units/big_ticks_)+1:std::ceil(units/big_ticks_)-1)*big_ticks_:units+(up?1:-1);
        this->setValue(decltype(this->value())(std::clamp(next*tick,double(this->minimum()),double(this->maximum()))));
    }
    void stepBy(int steps) override {
        const QPointer<NumericBox> alive(this);
        for(int i=0;i<std::abs(steps)&&alive;++i)step(steps>0,false);
    }
    void keyPressEvent(QKeyEvent* e) override {
        const int k=e->key();if(k==Qt::Key_Up||k==Qt::Key_Down||k==Qt::Key_PageUp||k==Qt::Key_PageDown){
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
}
JointLineOptions::JointLineOptions(QWidget* parent):QWidget(parent){
    setObjectName("joint-line-options");PreferenceSettings saved;use_mm_=saved.value("PrefInfo/UseMmForTool",0).toInt()!=0;saved.beginGroup("Tool/JointLineTool");
    const auto integer=[&](const char* key,int fallback){bool ok{};const auto n=saved.value(key,fallback).toLongLong(&ok);return ok?std::int32_t(std::clamp<qlonglong>(n,std::numeric_limits<std::int32_t>::min(),std::numeric_limits<std::int32_t>::max())):fallback;};
    const auto real=[&](const char* key,double fallback){bool ok{};const auto n=saved.value(key,fallback).toDouble(&ok);return ok?n:fallback;};
    auto& r=settings_.range;r.pen_type=integer("PenType",0);r.pen_width_mm=real("PenWidthMm",3);r.pen_width_px=integer("PenWidthPx",30);r.pressure_on=integer("PressureOn",0);r.sync_view_scale=integer("SyncViewScale",0);
    settings_.gap_mm=real("GapMm",.5);settings_.gap_px=integer("GapPx",5);settings_.line_width_mm=real("JointLineWidthMm",.2);settings_.line_width_px=integer("JointLineWidthPx",2);
    settings_.smooth_vector_width=integer("SmoothVectorWidth",0);settings_.smooth_dist_mm=real("SmoothDistMm",.4);settings_.smooth_dist_px=integer("SmoothDistPx",4);settings_.gather_vector_edge=integer("GatherVectorEdge",0);settings_.smooth_line=integer("SmoothLine",0);
    auto* form=new QFormLayout(this);range_=new QComboBox;range_->setObjectName("joint-line-form");range_->addItems({"自由笔","矩形范围","多边形范围","套索范围"});form->addRow("作用范围",range_);
    units_=new QComboBox;units_->setObjectName("joint-line-units");units_->addItems({"像素","毫米"});form->addRow("工具尺寸单位",units_);
    const std::array<const char*,4> names{"range-width","gap","width","smooth-distance"};
    const std::array<QString,4> labels{"范围宽度","接线距离","连接线宽","均一线宽的作用范围"};
    const std::array<int,4> maximum_px{200,50,20,50};const std::array<double,4> maximum_mm{20,5,2,5};
    auto& pen=settings_.range;
    const std::array<int*,4> px_values{&pen.pen_width_px,&settings_.gap_px,&settings_.line_width_px,&settings_.smooth_dist_px};
    const std::array<double*,4> mm_values{&pen.pen_width_mm,&settings_.gap_mm,&settings_.line_width_mm,&settings_.smooth_dist_mm};
    const auto toggle=[this,form](const char* name,const char* label,std::int32_t& value){
        auto* box=new QCheckBox(label);box->setObjectName(name);form->addRow(box);
        connect(box,&QCheckBox::toggled,this,[this,&value](bool on){value=on;refresh_controls();publish();});
        return box;
    };
    for(int i=0;i<4;++i){
        if(i==1)gather_=toggle("joint-line-gather","矢量线的端点集中到一点",settings_.gather_vector_edge);
        if(i==3)smooth_width_=toggle("joint-line-smooth-width","均一矢量线宽",settings_.smooth_vector_width);
        auto* px=pixels_[i]=new NumericBox<QSpinBox>(i==2?5:10);px->setObjectName(QString("joint-line-%1-px").arg(names[i]));px->setRange(1,maximum_px[i]);px->setSuffix(" px");form->addRow(labels[i],px);
        auto* mm=millimeters_[i]=new NumericBox<StylosWidthField>(i==2?5:10);mm->setObjectName(QString("joint-line-%1-mm").arg(names[i]));mm->setRange(.1,maximum_mm[i]);mm->setDecimals(1);mm->setSingleStep(.1);mm->setSuffix(" mm");form->addRow(labels[i],mm);
        connect(px,&QSpinBox::valueChanged,this,[this,field=px_values[i]](int n){*field=n;publish();});
        connect(mm,&QDoubleSpinBox::valueChanged,this,[this,field=mm_values[i]](double n){*field=n;publish();});
    }
    smooth_line_=toggle("joint-line-smooth-line","平滑矢量线",settings_.smooth_line);
    pressure_=new QCheckBox("笔压控制范围宽度");pressure_->setObjectName("joint-line-pressure");form->addRow(pressure_);
    sync_=new QCheckBox("范围宽度随视图倍率同步");sync_->setObjectName("joint-line-sync");form->addRow(sync_);
    note_=new QLabel;note_->setObjectName("joint-line-note");note_->setWordWrap(true);form->addRow(note_);
    auto* defaults=new QPushButton("恢复范围与尺寸默认值");defaults->setObjectName("joint-line-defaults");form->addRow(defaults);
    connect(range_,&QComboBox::currentIndexChanged,this,[this](int n){if(n>=0){settings_.range.pen_type=n;refresh_controls();publish();}});
    connect(units_,&QComboBox::currentIndexChanged,this,[this](int n){const bool enabled=n==1;PreferenceSettings().setValue("PrefInfo/UseMmForTool",int(enabled));const auto notify=units_changed;const QPointer alive(this);set_use_mm(enabled);if(alive&&notify)notify(enabled);});
    connect(pressure_,&QCheckBox::toggled,this,[this](bool b){settings_.range.pressure_on=b;publish();});connect(sync_,&QCheckBox::toggled,this,[this](bool b){settings_.range.sync_view_scale=b;publish();});
    connect(defaults,&QPushButton::clicked,this,[this]{
        const retas::JointLineSettings initial;auto value=settings_;value.range=initial.range;
        value.gap_mm=initial.gap_mm;value.gap_px=initial.gap_px;value.line_width_mm=initial.line_width_mm;value.line_width_px=initial.line_width_px;
        if(stylos_active_){value.smooth_dist_mm=initial.smooth_dist_mm;value.smooth_dist_px=initial.smooth_dist_px;}
        set_settings(value);const auto notify=changed;if(notify)notify();
    });refresh_controls();
}
void JointLineOptions::refresh_controls(){
    const QSignalBlocker a(range_),b(units_),c(pressure_),d(sync_);const auto& r=settings_.range;
    range_->setCurrentIndex(r.pen_type>=0&&r.pen_type<=3?r.pen_type:-1);units_->setCurrentIndex(use_mm_?1:0);pressure_->setChecked(r.pressure_on!=0);sync_->setChecked(r.sync_view_scale!=0);pressure_->setEnabled(r.pen_type==0);sync_->setEnabled(r.pen_type==0);
    auto* form=static_cast<QFormLayout*>(layout());
    const QSignalBlocker gather_block(gather_),width_block(smooth_width_),line_block(smooth_line_);
    gather_->setChecked(settings_.gather_vector_edge!=0);smooth_width_->setChecked(settings_.smooth_vector_width!=0);
    smooth_line_->setChecked(settings_.smooth_line!=0);
    for(auto* box:{gather_,smooth_width_,smooth_line_})form->setRowVisible(box,stylos_active_);
    const std::array<int,4> px{r.pen_width_px,settings_.gap_px,settings_.line_width_px,settings_.smooth_dist_px};
    const std::array<double,4> mm{r.pen_width_mm,settings_.gap_mm,settings_.line_width_mm,settings_.smooth_dist_mm};
    const std::array<double,4> fallback{3,.5,.2,.4};
    const bool ordinary_join=!stylos_active_||!settings_.gather_vector_edge;
    const std::array<bool,4> enabled{r.pen_type==0,ordinary_join,ordinary_join,settings_.smooth_vector_width!=0};
    for(int i=0;i<4;++i){
        const QSignalBlocker x(pixels_[i]),y(millimeters_[i]);
        pixels_[i]->setValue(px[i]);millimeters_[i]->setValue(std::isfinite(mm[i])?mm[i]:fallback[i]);
        pixels_[i]->setEnabled(enabled[i]);millimeters_[i]->setEnabled(enabled[i]);
        const bool visible=i!=3||stylos_active_;
        form->setRowVisible(pixels_[i],visible&&!use_mm_);form->setRowVisible(millimeters_[i],visible&&use_mm_);
    }
    const std::array<QString,4> notes{"划过范围，松笔时接线。Esc 取消。","拖出矩形范围，松开时接线。Esc 取消。","逐点围住范围；双击、Enter 或点击首点附近完成。Esc／右键撤回末点。","按住围住范围，松笔时接线。Esc／右键撤回末点。"};
    QString instruction=r.pen_type>=0&&r.pen_type<4?notes[r.pen_type]:QString("范围模式无效，请重新选择。");
    if(stylos_active_&&r.pen_type==0)instruction="划过范围，松笔时接线。";
    if(stylos_active_&&r.pen_type==1)instruction="拖出矩形范围，松开时接线。";
    if(stylos_active_&&r.pen_type==2)instruction="逐点围住范围。松开鼠标后，Esc 或右键撤回末点，Enter、双击或点击首点附近完成。";
    if(stylos_active_&&r.pen_type==3)instruction="按住鼠标围出范围，松开时接线。";
    note_->setText(instruction+" 本次操作使用按下时的接线距离、线宽和单位。");
}
void JointLineOptions::persist() const {
    PreferenceSettings saved;saved.beginGroup("Tool/JointLineTool");const auto& r=settings_.range;
    saved.setValue("PenType",r.pen_type);saved.setValue("PenWidthMm",r.pen_width_mm);saved.setValue("PenWidthPx",r.pen_width_px);saved.setValue("PressureOn",r.pressure_on);saved.setValue("SyncViewScale",r.sync_view_scale);
    saved.setValue("GapMm",settings_.gap_mm);saved.setValue("GapPx",settings_.gap_px);saved.setValue("JointLineWidthMm",settings_.line_width_mm);saved.setValue("JointLineWidthPx",settings_.line_width_px);
    saved.setValue("SmoothVectorWidth",settings_.smooth_vector_width);saved.setValue("SmoothDistMm",settings_.smooth_dist_mm);saved.setValue("SmoothDistPx",settings_.smooth_dist_px);saved.setValue("GatherVectorEdge",settings_.gather_vector_edge);saved.setValue("SmoothLine",settings_.smooth_line);
}
void JointLineOptions::publish(){persist();const auto notify=changed;if(notify)notify();}
void JointLineOptions::set_settings(retas::JointLineSettings s){settings_=s;refresh_controls();if(stylos_active_)bind_fields();persist();}
void JointLineOptions::set_use_mm(bool enabled){if(use_mm_==enabled)return;use_mm_=enabled;refresh_controls();if(stylos_active_&&bind_fields())publish();}
bool JointLineOptions::bind_fields(){
    std::array<double*,4> sizes{&settings_.range.pen_width_mm,&settings_.gap_mm,&settings_.line_width_mm,&settings_.smooth_dist_mm};
    bool updated=false;
    for(std::size_t i=0;i<sizes.size();++i)updated|=millimeters_[i]->bind_setting(*sizes[i],use_mm_);
    return updated;
}
bool JointLineOptions::set_stylos_active(bool active,retas::StylosInputPlatform platform){
    if(active==stylos_active_&&(!active||platform==platform_))return false;
    stylos_active_=active;platform_=platform;
    for(auto* field:millimeters_)field->configure(active,platform,1,field->minimum(),field->maximum());
    refresh_controls();
    if(active&&bind_fields()){publish();return true;}
    return false;
}
int JointLineOptions::option_state(std::uint32_t id) const {
    switch(id){case 2502:case 2509:case 2513:case 2521:case 2522:case 2523:case 2524:case 2525:case 2526:return 1;default:return 2;}
}
retas::CommandOutcome JointLineOptions::execute_option(std::uint32_t id){
    if(option_state(id)!=1)return {};auto& r=settings_.range;bool applied=true;
    if(id==2502){const auto next=std::int64_t(r.pen_type)+1;r.pen_type=next>3?0:std::int32_t(next);}
    else if(id==2509)r.pressure_on=!r.pressure_on;else if(id==2513)r.sync_view_scale=!r.sync_view_scale;
    else {const int field=id<=2522?0:id<=2524?1:2;const bool plus=id%2!=0;
        if(use_mm_){auto& value=field==0?r.pen_width_mm:field==1?settings_.gap_mm:settings_.line_width_mm;if(!std::isfinite(value))return {true,false,{}};
            const auto next=std::clamp(value+(plus?.1:-.1),.1,field==0?20.0:field==1?5.0:2.0);applied=next!=value;value=next;}
        else{auto& value=field==0?r.pen_width_px:field==1?settings_.gap_px:settings_.line_width_px;const auto next=std::int32_t(std::clamp<std::int64_t>(std::int64_t(value)+(plus?1:-1),1,field==0?200:field==1?50:20));applied=next!=value;value=next;}
    }
    if(applied){refresh_controls();publish();}return {true,applied,{}};
}
}
