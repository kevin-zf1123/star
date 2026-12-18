#include "stylos_pen_options.hpp"
#include "stylos_width_field.hpp"
#include "../preference_settings.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QSignalBlocker>
#include <QSpinBox>
#include <algorithm>

namespace paintman {
namespace {
class PenOptionsPage final : public QWidget {
public:
    QComboBox* units{};
    QComboBox* profile{};
    std::function<void(bool)> load;
    std::function<void()> size_changed;
};
const QString group="Tool/PenTool/";
QString field(const char* name,int index){return group+name+'-'+QString::number(index);}
int current_set(){return std::clamp(PreferenceSettings().value(group+"CurrentSet",0).toInt(),0,2);}
}
retas::StylosPenSettings current_stylos_pen_settings(){
    PreferenceSettings prefs;
    const auto index=current_set();
    retas::StylosPenSettings s;
    s.width_px=prefs.value(field("PenWidthPx",index),5).toInt();
    s.width_mm=prefs.value(field("PenWidthMm",index),.5).toDouble();
    s.pressure=prefs.value(field("PressureOn",index),0).toBool();
    s.sampling=prefs.value(field("SamplingOn",index),1).toBool();
    s.sampling_level=prefs.value(field("SamplingLevel",index),4).toInt();
    s.sharpen_corner=prefs.value(field("SharpenCorner",index),0).toBool();
    s.magnet=prefs.value(field("MagnetOn",index),0).toBool();
    s.magnet_power=prefs.value(field("MagnetPower",index),2).toInt();
    s.direct_draw=prefs.value(field("DirectDraw",index),0).toBool();
    s.in_on=prefs.value(field("InOn",index),0).toBool();
    s.out_on=prefs.value(field("OutOn",index),0).toBool();
    s.in_px=prefs.value(field("InLengthPx",index),50).toInt();
    s.out_px=prefs.value(field("OutLengthPx",index),50).toInt();
    s.in_mm=prefs.value(field("InLengthMm",index),5.).toDouble();
    s.out_mm=prefs.value(field("OutLengthMm",index),5.).toDouble();
    return s;
}
bool stylos_pen_option_supported(std::uint32_t id){
    return id==2501||(id>=2505&&id<=2510)||id==2521||id==2522;
}
void execute_stylos_pen_option(QWidget* panel,std::uint32_t id){
    auto* page=dynamic_cast<PenOptionsPage*>(panel);
    if(!page||!stylos_pen_option_supported(id))return;
    const int bank=page->profile->currentIndex();
    if(id==2501){
        page->profile->setCurrentIndex((bank+1)%3);
        return;
    }
    PreferenceSettings prefs;
    if(id>=2505&&id<=2510){
        static constexpr std::array keys{"InOn","OutOn","SamplingOn","MagnetOn","PressureOn","SharpenCorner"};
        const auto key=field(keys[id-2505],bank);
        prefs.setValue(key,int(!prefs.value(key,id==2507).toBool()));
    }else if(page->units->currentIndex()==1){
        const auto key=field("PenWidthMm",bank);
        const auto raw=prefs.value(key,.5).toDouble();
        if(!std::isfinite(raw))return;
        prefs.setValue(key,std::clamp(raw+(id==2521?.01:-.01),.01,10.));
    }else{
        const auto key=field("PenWidthPx",bank);
        const auto value=std::int64_t(prefs.value(key,5).toInt())+(id==2521?1:-1);
        prefs.setValue(key,int(std::clamp<std::int64_t>(value,1,100)));
    }
    page->load(true);
    if(id==2521||id==2522)page->size_changed();
}
void refresh_stylos_pen_units(QWidget* panel){
    auto* page=dynamic_cast<PenOptionsPage*>(panel);
    if(!page)return;
    const QSignalBlocker units_blocker(page->units),profile_blocker(page->profile);
    page->units->setCurrentIndex(PreferenceSettings().value("PrefInfo/UseMmForTool",1).toBool()?1:0);
    page->profile->setCurrentIndex(current_set());
    page->load(true);
}
QWidget* create_stylos_pen_options(const std::function<void(bool)>& units_changed,const std::function<void()>& size_changed){
    return create_stylos_pen_options(units_changed,size_changed,width_field_platform);
}
QWidget* create_stylos_pen_options(const std::function<void(bool)>& units_changed,const std::function<void()>& size_changed,
                                  retas::StylosInputPlatform platform){
    auto* page=new PenOptionsPage;page->size_changed=size_changed;
    page->setObjectName("stylos-pen-options");
    auto* form=new QFormLayout(page);
    auto* units=page->units=new QComboBox;units->setObjectName("stylos-pen-units");
    units->addItems({"像素","毫米"});
    units->setCurrentIndex(PreferenceSettings().value("PrefInfo/UseMmForTool",1).toBool()?1:0);
    form->addRow("工具尺寸单位",units);
    auto* profile=page->profile=new QComboBox;profile->setObjectName("stylos-pen-profile");
    profile->addItems({"1","2","3"});profile->setCurrentIndex(current_set());form->addRow("钢笔设置组",profile);
    auto* px=new QSpinBox;px->setRange(1,100);px->setSuffix(" px");form->addRow("像素笔宽",px);
    auto* mm=new StylosWidthField;mm->setObjectName("stylos-pen-width-mm");mm->configure(true,platform,2,.01,10);mm->setSuffix(" mm");form->addRow("物理笔宽",mm);
    auto* pressure=new QCheckBox("笔压控制线宽");form->addRow(pressure);
    auto* mean=new QCheckBox("手抖修正");form->addRow(mean);
    auto* level=new QSpinBox;level->setRange(1,20);form->addRow("修正强度",level);
    auto* corner=new QCheckBox("保留尖角");form->addRow(corner);
    auto* direct=new QCheckBox("直接描画");form->addRow(direct);
    auto* magnet=new QCheckBox("矢量磁吸");magnet->setObjectName("stylos-pen-magnet");form->addRow(magnet);
    auto* power=new QSpinBox;power->setRange(1,3);power->setObjectName("stylos-pen-magnet-power");form->addRow("磁吸强度",power);
    std::array<QCheckBox*,2> taper{};
    std::array<QSpinBox*,2> length_px{};
    std::array<StylosWidthField*,2> length_mm{};
    for(int i=0;i<2;++i){
        taper[i]=new QCheckBox(i?"收笔":"起笔");form->addRow(taper[i]);
        length_px[i]=new QSpinBox;length_px[i]->setRange(0,2000);length_px[i]->setSuffix(" px");form->addRow("长度（像素）",length_px[i]);
        length_mm[i]=new StylosWidthField;length_mm[i]->setObjectName(i?"stylos-pen-out-mm":"stylos-pen-in-mm");
        length_mm[i]->configure(true,platform,1,0,200);length_mm[i]->setSuffix(" mm");form->addRow("长度（毫米）",length_mm[i]);
    }
    const auto controls=[=]{mean->setEnabled(!direct->isChecked());corner->setEnabled(!direct->isChecked());
        magnet->setEnabled(!direct->isChecked());power->setEnabled(!direct->isChecked());
        level->setEnabled(!direct->isChecked()&&mean->isChecked());
        for(int i=0;i<2;++i){
            taper[i]->setEnabled(!direct->isChecked());
            const bool enabled=!direct->isChecked()&&taper[i]->isChecked();
            length_px[i]->setEnabled(enabled);length_mm[i]->setEnabled(enabled);
            form->setRowVisible(length_px[i],units->currentIndex()==0);
            form->setRowVisible(length_mm[i],units->currentIndex()==1);
        }
        form->setRowVisible(px,units->currentIndex()==0);
        form->setRowVisible(mm,units->currentIndex()==1);
    };
    page->load=[=](bool active){
        const bool metric=active&&units->currentIndex()==1;
        const auto bind=[&](StylosWidthField* box,const char* key,double raw){
            const auto value=box->bind(raw,metric);
            if(value!=raw)PreferenceSettings().setValue(field(key,profile->currentIndex()),value);
        };
        const QSignalBlocker a(px),b(mm),c(pressure),d(mean),e(level),f(corner),g(direct),h(magnet),j(power);
        const auto s=current_stylos_pen_settings();
        px->setValue(s.width_px);bind(mm,"PenWidthMm",s.width_mm);pressure->setChecked(s.pressure);
        mean->setChecked(s.sampling);level->setValue(s.sampling_level);corner->setChecked(s.sharpen_corner);
        direct->setChecked(s.direct_draw);magnet->setChecked(s.magnet);power->setValue(s.magnet_power);
        for(int i=0;i<2;++i){
            const QSignalBlocker t(taper[i]),p(length_px[i]),m(length_mm[i]);
            taper[i]->setChecked(i?s.out_on:s.in_on);length_px[i]->setValue(i?s.out_px:s.in_px);
            bind(length_mm[i],i?"OutLengthMm":"InLengthMm",i?s.out_mm:s.in_mm);
        }
        controls();
    };
    QObject::connect(units,&QComboBox::currentIndexChanged,page,[=](int i){
        page->load(true);units_changed(i==1);
    });
    QObject::connect(profile,&QComboBox::currentIndexChanged,page,[=](int i){PreferenceSettings().setValue(group+"CurrentSet",i);page->load(true);size_changed();});
    const auto write=[=](const char* key,QVariant value){PreferenceSettings().setValue(field(key,profile->currentIndex()),value);controls();};
    QObject::connect(px,&QSpinBox::valueChanged,page,[=](int v){write("PenWidthPx",v);size_changed();});
    QObject::connect(mm,&QDoubleSpinBox::valueChanged,page,[=](double v){write("PenWidthMm",v);size_changed();});
    QObject::connect(level,&QSpinBox::valueChanged,page,[=](int v){write("SamplingLevel",v);});
    QObject::connect(power,&QSpinBox::valueChanged,page,[=](int v){write("MagnetPower",v);});
    for(auto [box,key]:{std::pair{pressure,"PressureOn"},std::pair{mean,"SamplingOn"},
                        std::pair{corner,"SharpenCorner"},std::pair{direct,"DirectDraw"},std::pair{magnet,"MagnetOn"}})
        QObject::connect(box,&QCheckBox::toggled,page,[=](bool v){write(key,int(v));});
    for(int i=0;i<2;++i){
        QObject::connect(taper[i],&QCheckBox::toggled,page,[=](bool v){write(i?"OutOn":"InOn",int(v));});
        QObject::connect(length_px[i],&QSpinBox::valueChanged,page,[=](int v){write(i?"OutLengthPx":"InLengthPx",v);});
        QObject::connect(length_mm[i],&QDoubleSpinBox::valueChanged,page,[=](double v){write(i?"OutLengthMm":"InLengthMm",v);});
    }
    page->load(false);return page;
}
}
