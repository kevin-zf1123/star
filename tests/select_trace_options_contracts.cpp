#include "options/select_trace_options.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QPointer>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <cmath>
#include <iostream>
#include <stdexcept>
namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
template<class T> T* control(QObject& widget,const char* name){auto* value=widget.findChild<T*>(name);check(value,"control exists");return value;}
QStringList keys(){QSettings store;store.beginGroup("Tool/SelectTraceTool");auto result=store.childKeys();result.sort();return result;}
}
int main(int argc,char** argv){QApplication app(argc,argv);try{
    QTemporaryDir directory;check(directory.isValid(),"isolated settings directory");QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,directory.path());QCoreApplication::setOrganizationName("retas-select-trace-contracts");QCoreApplication::setApplicationName("options");QSettings{}.clear();
    {
        paintman::SelectTraceOptions options;check(!options.isEnabled()&&options.option_state(2502)==2&&!options.execute_option(2502).handled,"inactive provider gate");options.set_active(true);
        check(options.settings()==retas::SelectTraceSettings{},"trace and base constructor defaults");check(keys().isEmpty(),"activation does not write defaults");
        int notifications=0;options.changed=[&]{++notifications;};
        for(std::uint32_t id=2501;id<=2526;++id){const bool supported=id==2502||id==2503||id==2509||id==2513||id==2517||id==2521||id==2522;check(options.option_state(id)==(supported?1:2),"exact public query surface without Shrink command");}
        check(!options.execute_option(17401).handled&&!options.execute_option(2510).handled,"local IDs and public hole rejected");
        options.execute_option(2502);check(options.settings().pattern_raw==0,"public form toggles pattern");options.execute_option(2509);check(options.settings().pressure_on,"public pressure toggles pressure");options.execute_option(2513);check(options.settings().sync_view_scale,"public sync toggles sync");
        for(int expected:{1,2,3,0}){options.execute_option(2503);check(options.settings().create_type==expected,"native Trace override four-value shortcut cycle");}
        auto* combine=control<QComboBox>(options,"select-trace-combine");check(combine->count()==4,"shared dialog exposes four choices");combine->setCurrentIndex(3);check(options.settings().create_type==3,"dialog can explicitly select intersection");options.execute_option(2503);check(options.settings().create_type==0,"shortcut wraps direct intersection to replace");
        options.execute_option(2517);check(options.settings().move_image==1,"move command toggles base state");combine->setCurrentIndex(1);check(!control<QCheckBox>(options,"select-trace-move-image")->isEnabled(),"move checkbox only enabled in replace mode");
        control<QComboBox>(options,"select-trace-validation")->setCurrentIndex(2);check(options.settings().validation_mode==2,"validation control routes raw ShrinkType");
        control<QSpinBox>(options,"select-trace-width-px")->setValue(47);control<QDoubleSpinBox>(options,"select-trace-width-mm")->setValue(7.2);options.execute_option(2521);check(options.settings().width_px==48&&options.settings().width_mm==7.2,"pixel command modifies only active width");
        control<QComboBox>(options,"select-trace-units")->setCurrentIndex(1);options.execute_option(2522);check(std::abs(options.settings().width_mm-7.1)<1e-9&&options.settings().width_px==48,"metric command modifies only active width");check(QSettings{}.value("PrefInfo/UseMmForTool").toInt()==1,"units stored outside trace schema");
        auto settings=options.settings();settings.width_mm=20;settings.expand_on=7;settings.expand_mm=9.3;settings.expand_px=19;options.set_settings(settings);const auto bound=options.execute_option(2521);check(bound.handled&&!bound.applied,"width bound is handled without mutation");
        check(!options.findChild<QCheckBox*>("select-trace-expand-on")&&!options.findChild<QSpinBox*>("select-trace-expand-px"),"unconsumed Expand is not exposed as functional UI");
        check(notifications>10&&keys().isEmpty(),"controls notify without eager persistence");options.set_active(false);
        QStringList expected{"PenWidthMm","PenWidthPx","PressureOn","SyncViewScale","Pattern"};expected.sort();check(keys()==expected,"native trace override saves only five derived keys");
        QSettings{}.setValue("Tool/SelectTraceTool/PenWidthPx",63);options.set_active(true);check(options.settings().width_px==63,"reactivation reloads saved width");check(options.settings().create_type==1&&options.settings().validation_mode==2&&options.settings().expand_on==7&&options.settings().expand_mm==9.3&&options.settings().expand_px==19,"session base fields survive activation without persistence");
    }
    {
        paintman::SelectTraceOptions options;options.set_active(true);check(options.use_mm()&&options.settings().width_px==63&&options.settings().width_mm==20&&options.settings().pressure_on&&options.settings().sync_view_scale&&options.settings().pattern_raw==0,"new provider restores all five saved fields");check(options.settings().create_type==0&&options.settings().validation_mode==0&&options.settings().expand_on==0&&options.settings().expand_mm==0.2,"base constructor values reset in a new provider");
        options.set_active(false);QSettings{}.setValue("Tool/SelectTraceTool/PenWidthMm","invalid");QSettings{}.setValue("Tool/SelectTraceTool/Pattern",-7);options.set_active(true);check(options.settings().width_mm==20&&options.settings().pattern_raw==-7,"bad stored numeric preserves current native field and raw pattern survives");options.execute_option(2502);check(options.settings().pattern_raw==0,"pattern boolean toggle normalizes nonzero");
    }
    {
        QPointer<paintman::SelectTraceOptions> options=new paintman::SelectTraceOptions;options->set_active(true);options->changed=[&]{delete options.data();};const auto outcome=options->execute_option(2509);check(!options&&outcome.handled&&outcome.applied,"callback may destroy provider");
    }
    std::cout<<checks<<" select trace options checks passed\n";return 0;
}catch(const std::exception& error){std::cerr<<"after "<<checks<<" checks: "<<error.what()<<'\n';return 1;}}
