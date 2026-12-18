#include "options/line_volume_options.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPointer>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool b,const char* message){++checks;if(!b)throw std::runtime_error(message);}
void key(QWidget* target,int code,Qt::KeyboardModifiers mods=Qt::NoModifier){QKeyEvent e(QEvent::KeyPress,code,mods);QApplication::sendEvent(target,&e);}
template<class T> T* control(paintman::LineVolumeOptions& options,const char* suffix){auto* result=options.findChild<T*>(QString("line-volume-")+suffix);check(result,"dedicated line volume control exists");return result;}
void parameters(){
    paintman::LineVolumeOptions p;check(p.settings()==retas::LineVolumeSettings{},"native provider defaults restored independently");
    auto* type=control<QComboBox>(p,"type");auto* form=control<QComboBox>(p,"form");auto* units=control<QComboBox>(p,"units");
    auto* add_px=control<QSpinBox>(p,"add-px");auto* sub_px=control<QSpinBox>(p,"sub-px");auto* const_px=control<QSpinBox>(p,"const-px");
    auto* add_mm=control<QDoubleSpinBox>(p,"add-mm");auto* sub_mm=control<QDoubleSpinBox>(p,"sub-mm");auto* const_mm=control<QDoubleSpinBox>(p,"const-mm");
    auto* mult=control<QDoubleSpinBox>(p,"mult");auto* div=control<QDoubleSpinBox>(p,"div");auto* whole=control<QCheckBox>(p,"whole-line");
    check(type->count()==5&&form->count()==4,"all native arithmetic and range choices exist");
    check(add_px->minimum()==1&&add_px->maximum()==20&&sub_px->maximum()==20&&const_px->maximum()==100,"native pixel limits differ between delta and constant modes");
    check(add_mm->minimum()==.01&&add_mm->maximum()==2&&add_mm->decimals()==2&&sub_mm->minimum()==.01&&const_mm->minimum()==.1&&const_mm->maximum()==10&&const_mm->decimals()==1,"native physical delta and constant precision/ranges are distinct");
    check(mult->minimum()==1&&mult->maximum()==5&&mult->decimals()==2&&div->minimum()==.1&&div->maximum()==1&&div->decimals()==2,"direct multiply and Div factors have their own native ranges");
    for(int n=0;n<5;++n){type->setCurrentIndex(n);check(add_px->isEnabled()==(n==0)&&sub_px->isEnabled()==(n==1)&&mult->isEnabled()==(n==2)&&div->isEnabled()==(n==3)&&const_px->isEnabled()==(n==4)&&whole->isEnabled(),"only the selected numeric group is enabled without restricting WholeLine");}
    int changes{};p.changed=[&]{++changes;};type->setCurrentIndex(0);add_px->setValue(17);type->setCurrentIndex(1);sub_px->setValue(9);type->setCurrentIndex(4);const_px->setValue(77);
    type->setCurrentIndex(2);mult->setValue(2.34);type->setCurrentIndex(3);div->setValue(.67);whole->setChecked(true);
    bool metric=false;p.units_changed=[&](bool value){metric=value;};units->setCurrentIndex(1);check(metric&&QSettings().value("PrefInfo/UseMmForTool").toInt()==1,"unit selection publishes global preference");
    type->setCurrentIndex(0);add_mm->setValue(.27);key(add_mm,Qt::Key_Up);check(p.settings().add_mm==.3,"physical delta Up truncates to the popup tenth grid before one step");
    key(add_mm,Qt::Key_PageUp);check(p.settings().add_mm==.5,"physical delta PageUp aligns to the next half millimeter");
    add_mm->setValue(.1);key(add_mm,Qt::Key_Down);check(p.settings().add_mm==.01,"popup zero step clamps to the separate two-decimal edit minimum");
    key(add_mm,Qt::Key_Up);check(p.settings().add_mm==.1,"minimum .01 advances to the popup .1 grid");
    type->setCurrentIndex(2);mult->setValue(2.34);mult->stepUp();check(p.settings().mult==2.4,"spin arrow uses popup truncation and tenth step too");
    key(mult,Qt::Key_PageUp);check(p.settings().mult==2.5,"factor large step reaches next half factor");mult->setValue(2.34);
    type->setCurrentIndex(3);div->setValue(.67);key(div,Qt::Key_Down);check(p.settings().div==.5,"factor down starts from truncated popup grid");div->setValue(.67);
    type->setCurrentIndex(1);sub_mm->setValue(.43);type->setCurrentIndex(4);const_mm->setValue(3.7);form->setCurrentIndex(2);
    key(const_mm,Qt::Key_PageUp);check(p.settings().const_mm==4,"constant width uses the same half-millimeter large step");
    units->setCurrentIndex(0);const_px->setValue(77);key(const_px,Qt::Key_PageUp);check(p.settings().const_px==80,"pixel popup uses strict five-pixel large steps");const_px->setValue(77);units->setCurrentIndex(1);
    check(!control<QSpinBox>(p,"width-px")->isEnabled()&&!control<QCheckBox>(p,"pressure")->isEnabled(),"non-freehand ranges disable pen-specific controls");
    const auto saved=p.settings();paintman::LineVolumeOptions restarted;
    check(restarted.settings()==saved&&saved.add_px==17&&saved.sub_px==9&&saved.const_px==77&&saved.mult==2.34&&saved.div==.67&&saved.whole_line==1&&changes>0,"restart restores all modes and both units without reciprocal Div conversion");
    QSettings raw;raw.beginGroup("Tool/LineVolumeTool");check(raw.allKeys().size()==15&&raw.value("Div").toDouble()==.67&&!raw.contains("Color"),"fifteen native provider keys persist independently of current color");
    raw.endGroup();raw.beginGroup("Tool/BlurTool");check(raw.allKeys().isEmpty(),"line volume settings do not rewrite another filter provider");
}
void deleted_editor(){
    auto* p=new paintman::LineVolumeOptions;QPointer<paintman::LineVolumeOptions> alive(p);p->set_settings({});p->set_use_mm(false);
    auto* box=control<QSpinBox>(*p,"add-px");box->setKeyboardTracking(false);box->findChild<QLineEdit*>()->setText("4");
    p->changed=[p]{delete p;};key(box,Qt::Key_Up);check(!alive,"committing typed input may destroy its provider without a subsequent stale numeric step");
}
void commands(){
    paintman::LineVolumeOptions p;p.set_settings({});p.set_use_mm(false);int notifications{};p.changed=[&]{++notifications;};
    for(std::uint32_t id=2501;id<=2526;++id){const bool supported=id==2502||id==2509||id==2513||id==2521||id==2522;const auto before=p.settings();
        check(p.option_state(id)==(supported?1:2)&&p.settings()==before,"public option query is read-only and limited to the inherited range commands");
        if(!supported)check(!p.execute_option(id).handled&&p.settings()==before,"unsupported option does not fall through to tool arithmetic or color");
    }
    p.execute_option(2502);p.execute_option(2509);p.execute_option(2513);p.execute_option(2521);
    check(p.settings().range.pen_type==1&&p.settings().range.pressure_on==1&&p.settings().range.sync_view_scale==1&&p.settings().range.pen_width_px==31&&p.settings().add_px==1,"shared commands edit range settings without changing the selected width operation");
    auto values=p.settings();values.range.pen_width_px=200;p.set_settings(values);const auto notified=notifications;auto outcome=p.execute_option(2521);
    check(outcome.handled&&!outcome.applied&&notifications==notified,"clamped width command is handled without duplicate publication");
    values.add_mm=.123456;values.mult=2.34567;values.div=.765432;p.set_settings(values);p.execute_option(2509);
    paintman::LineVolumeOptions again;check(again.settings().add_mm==values.add_mm&&again.settings().mult==values.mult&&again.settings().div==values.div,"unrelated edits preserve raw provider doubles beyond displayed precision");
}
}
int main(int argc,char** argv){QApplication app(argc,argv);QStandardPaths::setTestModeEnabled(true);QTemporaryDir settings;QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());QCoreApplication::setOrganizationName("PaintManLineVolumeContracts");QCoreApplication::setApplicationName("Options");
    try{parameters();commands();deleted_editor();std::cout<<"PASS "<<checks<<" LineVolume options contracts\n";return 0;}
    catch(const std::exception& e){std::cerr<<"FAIL after "<<checks<<" checks: "<<e.what()<<"\n";return 1;}}
