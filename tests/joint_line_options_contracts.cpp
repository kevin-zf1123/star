#include "options/joint_line_options.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QKeyEvent>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <iostream>
#include <stdexcept>
namespace {
int checks{};
void check(bool b,const char* message){++checks;if(!b)throw std::runtime_error(message);}
void key(QWidget* target,int code){QKeyEvent e(QEvent::KeyPress,code,Qt::NoModifier);QApplication::sendEvent(target,&e);}
template<class T> T* control(paintman::JointLineOptions& options,const char* suffix){auto* result=options.findChild<T*>(QString("joint-line-")+suffix);check(result,"dedicated JointLine control exists");return result;}
void parameters(){
    paintman::JointLineOptions p;check(p.settings()==retas::JointLineSettings{},"provider starts with all fourteen native defaults");
    auto* form=control<QComboBox>(p,"form");auto* units=control<QComboBox>(p,"units");auto* gap_px=control<QSpinBox>(p,"gap-px");auto* width_px=control<QSpinBox>(p,"width-px");auto* range_px=control<QSpinBox>(p,"range-width-px");
    auto* gap_mm=control<QDoubleSpinBox>(p,"gap-mm");auto* width_mm=control<QDoubleSpinBox>(p,"width-mm");
    check(form->count()==4&&gap_px->minimum()==1&&gap_px->maximum()==50&&width_px->maximum()==20&&range_px->maximum()==200,"range, gap and joint width have distinct native pixel limits");
    check(gap_mm->minimum()==.1&&gap_mm->maximum()==5&&width_mm->minimum()==.1&&width_mm->maximum()==2&&gap_mm->singleStep()==.1&&gap_mm->decimals()==1,"gap and width metric limits and precision match their dialog");
    gap_px->setValue(13);key(gap_px,Qt::Key_PageUp);check(p.settings().gap_px==20,"PageUp moves gap to the next strict ten-pixel boundary");key(gap_px,Qt::Key_PageDown);check(p.settings().gap_px==10,"PageDown from a boundary moves to the previous boundary");
    auto* joint_px=control<QSpinBox>(p,"width-px");joint_px->setValue(13);key(joint_px,Qt::Key_PageUp);check(p.settings().line_width_px==15,"joint width overrides large step to five pixels, unlike Gap");
    int unit_notices{};p.units_changed=[&](bool b){unit_notices+=b?1:10;};units->setCurrentIndex(1);gap_mm->setValue(1.3);key(gap_mm,Qt::Key_Up);check(p.settings().gap_mm==1.4,"Up advances gap by a tenth of a millimeter");key(gap_mm,Qt::Key_PageUp);check(p.settings().gap_mm==2,"PageUp aligns metric gap to the next whole millimeter");
    auto* joint_mm=control<QDoubleSpinBox>(p,"width-mm");joint_mm->setValue(1.3);key(joint_mm,Qt::Key_PageUp);check(p.settings().line_width_mm==1.5,"joint width uses half-millimeter large steps independently of Gap");
    check(unit_notices==1&&QSettings().value("PrefInfo/UseMmForTool").toInt()==1,"units publish the shared preference");
    form->setCurrentIndex(2);check(!range_px->isEnabled()&&!control<QCheckBox>(p,"pressure")->isEnabled()&&gap_px->isEnabled()&&width_px->isEnabled(),"point-list form disables only range pen controls");
    auto settings=p.settings();settings.smooth_vector_width=-7;settings.smooth_dist_mm=.456789;settings.smooth_dist_px=-9;settings.gather_vector_edge=11;settings.smooth_line=-5;settings.gap_mm=1.234567;p.set_settings(settings);width_px->setValue(7);
    paintman::JointLineOptions restart;check(restart.settings().smooth_vector_width==-7&&restart.settings().smooth_dist_mm==.456789&&restart.settings().smooth_dist_px==-9&&restart.settings().gather_vector_edge==11&&restart.settings().smooth_line==-5&&restart.settings().gap_mm==1.234567,"unrelated visible edit preserves hidden flags and undisplayed numeric precision across restart");
    QSettings saved;saved.beginGroup("Tool/JointLineTool");check(saved.allKeys().size()==14&&!saved.contains("Color"),"profile contains only the fourteen native JointLine keys");saved.endGroup();saved.beginGroup("Tool/LineVolumeTool");check(saved.allKeys().isEmpty(),"JointLine does not rewrite LineVolume settings");
    check(!p.findChild<QWidget*>("joint-line-smooth")&&!p.findChild<QWidget*>("joint-line-gather"),"no invented UI writer is added for hidden native fields");
    control<QPushButton>(p,"defaults")->click();const auto reset=p.settings();
    check(reset.range==retas::FilterToolRangeSettings{}&&reset.gap_px==5&&reset.gap_mm==.5&&reset.line_width_px==2&&reset.line_width_mm==.2
        &&reset.smooth_vector_width==-7&&reset.smooth_dist_mm==.456789&&reset.smooth_dist_px==-9&&reset.gather_vector_edge==11&&reset.smooth_line==-5,
        "visible defaults reset leaves all five hidden profile fields unchanged");
}
void commands_and_callbacks(){
    paintman::JointLineOptions p;p.set_settings({});p.set_use_mm(false);int notices{};p.changed=[&]{++notices;};
    for(std::uint32_t id=2501;id<=2526;++id){const bool supported=id==2502||id==2509||id==2513||(id>=2521&&id<=2526);const auto before=p.settings();
        check(p.option_state(id)==(supported?1:2)&&p.settings()==before,"query is read-only and supports only recovered range/gap/width commands");
        if(!supported)check(!p.execute_option(id).handled&&p.settings()==before,"unsupported commands have no fallback or settings effects");}
    for(auto id:{2523u,2525u})check(p.execute_option(id).applied,"gap and width increment commands apply");
    check(p.settings().gap_px==6&&p.settings().line_width_px==3&&p.settings().range.pen_width_px==30,"2523/2525 affect only the corresponding operation field");p.execute_option(2524);p.execute_option(2526);check(p.settings().gap_px==5&&p.settings().line_width_px==2,"2524/2526 decrement the corresponding operation field");
    p.set_use_mm(true);p.execute_option(2523);p.execute_option(2525);check(std::abs(p.settings().gap_mm-.6)<1e-12&&std::abs(p.settings().line_width_mm-.3)<1e-12&&p.settings().gap_px==5&&p.settings().line_width_px==2,"metric commands preserve independent pixel channels");
    p.execute_option(2502);p.execute_option(2509);p.execute_option(2513);p.execute_option(2521);check(p.settings().range.pen_type==1&&p.settings().range.pressure_on==1&&p.settings().range.sync_view_scale==1&&std::abs(p.settings().range.pen_width_mm-3.1)<1e-12,"base options remain independently routed");
    auto settings=p.settings();settings.gap_mm=5;p.set_settings(settings);const auto before=notices;auto outcome=p.execute_option(2523);check(outcome.handled&&!outcome.applied&&notices==before,"clamped command is handled without a duplicate publication");
    p.changed=[&]{auto newest=p.settings();newest.gap_px=37;p.set_settings(newest);};p.execute_option(2509);check(p.settings().gap_px==37,"callback's newer provider snapshot is retained");
    auto* dying=new paintman::JointLineOptions;QPointer<paintman::JointLineOptions> alive(dying);dying->changed=[dying]{delete dying;};outcome=dying->execute_option(2509);check(!alive&&outcome.handled&&outcome.applied,"public option returns safely after callback destroys provider");
}
}
int main(int argc,char** argv){QApplication app(argc,argv);QStandardPaths::setTestModeEnabled(true);QTemporaryDir settings;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());QCoreApplication::setOrganizationName("PaintManJointLineContracts");QCoreApplication::setApplicationName("Options");
    try{parameters();commands_and_callbacks();std::cout<<"PASS "<<checks<<" JointLine options contracts\n";}
    catch(const std::exception& e){std::cerr<<"FAIL after "<<checks<<" checks: "<<e.what()<<'\n';return 1;}}
