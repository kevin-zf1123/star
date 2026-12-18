#include <QTabBar>
#include "extended_tool_options.hpp"
#include "../preference_settings.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QSignalBlocker>
#include <QScrollArea>

namespace paintman {
namespace {
constexpr const char* owners[]{"PolylineTool","GradationTool","StampTool","LineSmoothTool","LinePushTool"};
template<class T,class Load>void load_owner(int page,T& value,Load load){
    if(auto root=native_preferences_root()){
        if(auto host=retas::NativePreferenceHost::open(*root,"Tool\\"+std::string(owners[page]),1,native_preferences_encoding()))value=load(*host,value);
    }
}
}
ExtendedToolOptions::ExtendedToolOptions(QWidget* parent,retas::StylosInputPlatform platform):QTabWidget(parent){
    tabBar()->hide();setDocumentMode(true);
    setObjectName("extended-tool-options");
    load_owner(0,polyline,[](auto& host,auto value){return retas::load_polyline_tool_preferences(host,value);});
    load_owner(1,gradation,[](auto& host,auto value){return retas::load_gradation_tool_preferences(host,value);});
    load_owner(2,stamp,[](auto& host,auto value){return retas::load_stamp_tool_preferences(host,value);});
    load_owner(3,smooth,[](auto& host,auto value){return retas::load_line_smooth_tool_preferences(host,value);});
    if(!native_preferences_root()){
        const auto bytes=QSettings().value("Tool/GradationTool/Archive").toByteArray();
        if(!bytes.isEmpty())gradation=retas::load_gradation_tool_preferences(retas::decode_preference_archive(std::span(reinterpret_cast<const std::uint8_t*>(bytes.data()),std::size_t(bytes.size()))));
    }
    std::array<QFormLayout*,5> forms{};const char* names[]{"折线／曲线","渐变","印章","线条平滑","线抓"};
    for(int page=0;page<int(forms.size());++page){auto* widget=new QWidget;forms[page]=new QFormLayout(widget);auto* scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setWidget(widget);addTab(scroll,names[page]);}
    const auto publish=[this](int page){try{save(page);if(changed)changed();}catch(const std::exception& e){QMessageBox::warning(this,"工具偏好",QString::fromUtf8(e.what()));}};
    const auto integer=[&](int page,const char* key,const char* label,auto& value,int low,int high){
        using T=std::remove_reference_t<decltype(value)>;PreferenceSettings saved;const auto path="Tool/"+QString(owners[page])+"/"+key;
        if(page==4||!native_preferences_root())value=T(saved.value(path,qint64(value)).toLongLong());
        auto* box=new QSpinBox;box->setObjectName("extended-"+QString(key)+"-"+QString::number(page));box->setRange(low,high);box->setValue(int(value));forms[page]->addRow(label,box);
        connect(box,&QSpinBox::valueChanged,this,[&,page,path,publish](int next){value=T(next);if(page==4||!native_preferences_root())PreferenceSettings().setValue(path,next);publish(page);});
    };
    const auto real=[&](int page,const char* key,const char* label,double& value){
        const auto path="Tool/"+QString(owners[page])+"/"+key;if(page==4||!native_preferences_root())value=PreferenceSettings().value(path,value).toDouble();
        auto* box=new QDoubleSpinBox;box->setObjectName("extended-"+QString(key)+"-"+QString::number(page));box->setRange(0,100000);box->setDecimals(6);box->setValue(value);forms[page]->addRow(label,box);
        connect(box,&QDoubleSpinBox::valueChanged,this,[&,page,path,publish](double next){value=next;if(page==4||!native_preferences_root())PreferenceSettings().setValue(path,next);publish(page);});
    };
    const auto boolean=[&](int page,const char* key,const char* label,std::int32_t& value){
        const auto path="Tool/"+QString(owners[page])+"/"+key;if(!native_preferences_root())value=PreferenceSettings().value(path,value).toInt();
        auto* box=new QCheckBox(label);box->setObjectName("extended-"+QString(key)+"-"+QString::number(page));box->setChecked(value!=0);forms[page]->addRow(box);
        connect(box,&QCheckBox::toggled,this,[&,page,path,publish](bool next){value=int(next);if(!native_preferences_root())PreferenceSettings().setValue(path,int(next));publish(page);});
    };
    const auto color=[&](int page,const char* key,const char* label,std::uint64_t& value){
        const auto path="Tool/"+QString(owners[page])+"/"+key;if(!native_preferences_root())value=PreferenceSettings().value(path,qulonglong(value)).toULongLong();
        auto* input=new QLineEdit(QString("%1").arg(value,16,16,QChar('0')));input->setObjectName("extended-"+QString(key));forms[page]->addRow(label,input);
        connect(input,&QLineEdit::editingFinished,this,[&,page,path,publish,input]{bool valid{};const auto next=input->text().toULongLong(&valid,16);if(valid&&input->text().size()==16){value=next;if(page==4||!native_preferences_root())PreferenceSettings().setValue(path,next);publish(page);}});
    };
    boolean(0,"Curve","曲线",polyline.curve);boolean(0,"CloseShape","闭合形状",polyline.close_shape);boolean(0,"CreateLine","绘制轮廓",polyline.create_line);color(0,"PenColor","轮廓颜色 A:B:G:R (16-bit)",polyline.pen_color);
    real(0,"PenWidthMm","轮廓宽度 mm",polyline.pen_width_mm);integer(0,"PenWidthPx","轮廓宽度 px",polyline.pen_width_px,0,100000);boolean(0,"CreateFill","填充",polyline.create_fill);color(0,"FillColor","填充颜色 A:B:G:R (16-bit)",polyline.fill_color);
    boolean(0,"MagnetOn","磁吸",polyline.magnet_on);integer(0,"MagnetPower","磁吸强度",polyline.magnet_power,0,100);boolean(0,"AngleLock","锁定角度",polyline.angle_lock);
    integer(1,"Type","类型（1 线性，2 椭圆）",gradation.type,1,2);boolean(1,"AngleLock","锁定角度",gradation.angle_lock);boolean(1,"Add","叠加",gradation.add);integer(1,"DitherChoice","抖动（0–3）",gradation.dither_choice,0,3);
    auto* stops=new QTableWidget(int(gradation.stops.size()),2);stops->setObjectName("gradient-stops");stops->setHorizontalHeaderLabels({"位置","颜色 A:B:G:R (16-bit)"});stops->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);forms[1]->addRow(stops);
    const auto refresh=[this,stops]{const QSignalBlocker guard(stops);stops->setRowCount(int(gradation.stops.size()));for(int i=0;i<stops->rowCount();++i){stops->setItem(i,0,new QTableWidgetItem(QString::number(gradation.stops[i].position,'g',9)));stops->setItem(i,1,new QTableWidgetItem(QString("%1").arg(gradation.stops[i].color,16,16,QChar('0'))));}};refresh();
    connect(stops,&QTableWidget::cellChanged,this,[this,stops,publish](int row,int column){bool valid{};if(column==0){const auto next=stops->item(row,column)->text().toFloat(&valid);if(valid)gradation.stops[row].position=next;}else{const auto text=stops->item(row,column)->text();const auto next=text.toULongLong(&valid,16);valid&=text.size()==16;if(valid)gradation.stops[row].color=next;}if(valid)publish(1);});
    auto* add=new QPushButton("添加停止点");auto* remove=new QPushButton("删除停止点");forms[1]->addRow(add,remove);
    connect(add,&QPushButton::clicked,this,[this,refresh,publish]{if(gradation.stops.size()>=retas::gradation_max_stops)return;gradation.stops.push_back({0xffffffffffffffffull,1});refresh();publish(1);});
    connect(remove,&QPushButton::clicked,this,[this,stops,refresh,publish]{const int row=stops->currentRow();if(row<0||row>=int(gradation.stops.size()))return;gradation.stops.erase(gradation.stops.begin()+row);refresh();publish(1);});
    real(2,"PenWidthMm","宽度 mm",stamp.width_mm);integer(2,"PenWidthPx","宽度 px",stamp.width_px,0,100000);integer(2,"Hardness","硬度 %",stamp.hardness,0,100);integer(2,"Interval","间隔 %",stamp.interval,0,1000);integer(2,"MaskMode","蒙版模式",stamp.mask_mode,0,2);integer(2,"Pattern","形状（0 方形，1 圆形）",stamp.pattern,0,1);boolean(2,"PressureOn","笔压控制大小",stamp.pressure_on);boolean(2,"PressureOnOpacity","笔压控制浓度",stamp.pressure_on_opacity);
    integer(3,"SmoothLevel","平滑强度",smooth.smooth_level,1,20);
    boolean(3,"SmoothCorner","平滑角",smooth.smooth_corner);
    boolean(3,"WholeLine","整条矢量线",smooth.whole_line);
    if(!native_preferences_root())smooth.pen_type=PreferenceSettings().value("Tool/LineSmoothTool/PenType",0).toInt();
    auto* range=new QComboBox;range->setObjectName("extended-PenType-3");
    range->addItems({"笔刷","矩形","折线","套索"});range->setCurrentIndex(smooth.pen_type);forms[3]->addRow("作用范围",range);
    const QString smooth_width_path="Tool/LineSmoothTool/PenWidthMm";
    if(!native_preferences_root())smooth.pen_width_mm=PreferenceSettings().value(smooth_width_path,smooth.pen_width_mm).toDouble();
    smooth_width_=new StylosWidthField;smooth_width_->setObjectName("extended-PenWidthMm-3");
    smooth_width_->configure(true,platform,1,.1,20);smooth_width_->bind(smooth.pen_width_mm,false);
    forms[3]->addRow("范围笔宽（毫米）",smooth_width_);
    connect(smooth_width_,&QDoubleSpinBox::valueChanged,this,[this,smooth_width_path,publish](double next){
        smooth.pen_width_mm=next;
        if(!native_preferences_root())PreferenceSettings().setValue(smooth_width_path,next);
        publish(3);
    });
    integer(3,"PenWidthPx","范围笔宽（像素）",smooth.pen_width_px,1,200);
    boolean(3,"PressureOn","笔压控制范围",smooth.pressure_on);
    boolean(3,"SyncViewScale","范围随视图缩放",smooth.sync_view_scale);
    auto* px=findChild<QSpinBox*>("extended-PenWidthPx-3");
    auto* pressure=findChild<QCheckBox*>("extended-PressureOn-3");
    auto* sync=findChild<QCheckBox*>("extended-SyncViewScale-3");
    metric_=PreferenceSettings().value("PrefInfo/UseMmForTool",0).toBool();
    refresh_smooth_=[this,form=forms[3],px,pressure,sync]{
        const bool brush=smooth.pen_type==0;
        smooth_width_->setEnabled(brush);px->setEnabled(brush);pressure->setEnabled(brush);sync->setEnabled(brush);
        form->setRowVisible(smooth_width_,metric_);form->setRowVisible(px,!metric_);
    };
    connect(range,&QComboBox::currentIndexChanged,this,[this,publish](int next){
        if(next<0)return;
        smooth.pen_type=next;
        if(!native_preferences_root())PreferenceSettings().setValue("Tool/LineSmoothTool/PenType",next);
        refresh_smooth_();publish(3);
    });
    refresh_smooth_();
    auto* mode=new QComboBox;
    mode->setObjectName("extended-LinePushType-4");
    mode->addItems({"两端固定","固定一端","两端自由","平行移动整条线"});
    const QString mode_path="Tool/LinePushTool/LinePushType";
    const int saved_mode=PreferenceSettings().value(mode_path,int(push.mode)).toInt();
    push.mode=retas::LinePushMode(std::clamp(saved_mode,0,3));
    mode->setCurrentIndex(int(push.mode));
    forms[4]->addRow("移动方式",mode);
    const QString radius_path="Tool/LinePushTool/PushAreaSizeMm";
    push.area_mm=PreferenceSettings().value(radius_path,push.area_mm).toDouble();
    push_radius_=new StylosWidthField;
    push_radius_->setObjectName("extended-PushAreaSizeMm-4");
    push_radius_->configure(true,platform,1,.1,10);
    push_radius_->bind(push.area_mm,false);
    forms[4]->addRow("抓起范围（毫米）",push_radius_);
    connect(push_radius_,&QDoubleSpinBox::valueChanged,this,[this,radius_path,publish](double next){
        push.area_mm=next;PreferenceSettings().setValue(radius_path,next);publish(4);
    });
    integer(4,"PushAreaSizePx","抓起范围（像素）",push.area_px,1,100);
    integer(4,"PushPower","抓起程度",push.power,1,20);
    auto* radius_px=findChild<QSpinBox*>("extended-PushAreaSizePx-4");
    auto* strength=findChild<QSpinBox*>("extended-PushPower-4");
    refresh_push_=[this,form=forms[4],radius_px,strength]{
        form->setRowVisible(push_radius_,metric_);
        form->setRowVisible(radius_px,!metric_);
        strength->setEnabled(push.mode!=retas::LinePushMode::Translate);
    };
    connect(mode,&QComboBox::currentIndexChanged,this,[this,mode_path,publish](int next){
        if(next<0)return;
        push.mode=retas::LinePushMode(next);
        PreferenceSettings().setValue(mode_path,next);
        refresh_push_();publish(4);
    });
    refresh_push_();
    auto* apply=new QPushButton("平滑当前线条");apply->setObjectName("line-smooth-apply");forms[3]->addRow(apply);connect(apply,&QPushButton::clicked,this,[this]{if(smooth_requested)smooth_requested();});
}
void ExtendedToolOptions::save(int page){
    if(page==4){flush_native_preferences();return;}
    auto root=native_preferences_root();if(!root){if(page==1){const auto bytes=retas::encode_preference_archive(retas::store_gradation_tool_preferences(gradation));QSettings().setValue("Tool/GradationTool/Archive",QByteArray(reinterpret_cast<const char*>(bytes.data()),int(bytes.size())));}return;}flush_native_preferences();
    if(page==3){retas::save_line_smooth_tool_preferences(*root,smooth,native_preferences_encoding());return;}
    auto host=retas::NativePreferenceHost::open(*root,"Tool\\"+std::string(owners[page]),2,native_preferences_encoding());
    if(page==0)retas::append_polyline_tool_preferences(*host,polyline);else if(page==1)retas::append_gradation_tool_preferences(*host,gradation);else retas::append_stamp_tool_preferences(*host,stamp);host->close();
}
void ExtendedToolOptions::bind_active_range(){
    if(active_range_page_==3){
        if(!smooth_width_->bind_setting(smooth.pen_width_mm,metric_))return;
        if(!native_preferences_root())PreferenceSettings().setValue("Tool/LineSmoothTool/PenWidthMm",smooth.pen_width_mm);
    }else if(active_range_page_==4){
        if(!push_radius_->bind_setting(push.area_mm,metric_))return;
        PreferenceSettings().setValue("Tool/LinePushTool/PushAreaSizeMm",push.area_mm);
    }else return;
    save(active_range_page_);if(changed)changed();
}
void ExtendedToolOptions::set_smooth_metric(bool metric){
    const bool unit_changed=metric_!=metric;
    metric_=metric;if(refresh_smooth_)refresh_smooth_();if(refresh_push_)refresh_push_();
    if(unit_changed)bind_active_range();
}
bool ExtendedToolOptions::smooth_option_supported(std::uint32_t id)const{
    return id==2502||id==2509||id==2513||id==2521||id==2522;
}
void ExtendedToolOptions::execute_smooth_option(std::uint32_t id){
    if(id==2502)findChild<QComboBox*>("extended-PenType-3")->setCurrentIndex((std::clamp(smooth.pen_type,0,3)+1)%4);
    else if(id==2509)findChild<QCheckBox*>("extended-PressureOn-3")->toggle();
    else if(id==2513)findChild<QCheckBox*>("extended-SyncViewScale-3")->toggle();
    else if(id==2521||id==2522){
        const int delta=id==2521?1:-1;
        if(metric_){auto* box=findChild<QDoubleSpinBox*>("extended-PenWidthMm-3");box->setValue(box->value()+delta*.1);}
        else{auto* box=findChild<QSpinBox*>("extended-PenWidthPx-3");box->setValue(box->value()+delta);}
    }
}
void ExtendedToolOptions::set_active_tool(const QString& tool){
    const int previous=active_range_page_;
    active_range_page_=tool=="LPUS"?4:tool=="LSMT"?3:-1;
    if(active_range_page_>=0)setCurrentIndex(active_range_page_);
    else if(tool=="PLLN")setCurrentIndex(0);else if(tool=="GRAD")setCurrentIndex(1);else if(tool=="STMP")setCurrentIndex(2);
    if(active_range_page_!=previous)bind_active_range();
}
}
