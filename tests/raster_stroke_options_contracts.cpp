#include "options/raster_stroke_options.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QPointer>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
template<class T> T* control(QObject& widget,const char* name){auto* result=widget.findChild<T*>(name);check(result,"provider control exists");return result;}
QStringList keys(const QString& group){QSettings store;store.beginGroup(group);auto result=store.childKeys();result.sort();return result;}
QStringList sorted(QStringList values){values.sort();return values;}
}

int main(int argc,char** argv){QApplication app(argc,argv);try{
    QTemporaryDir directory;check(directory.isValid(),"settings test directory exists");
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,directory.path());
    QCoreApplication::setOrganizationName("retas-raster-stroke-contracts");QCoreApplication::setApplicationName("isolated-options");
    QSettings{}.clear();
    retas::BrushToolSettings saved_brush;retas::AirbrushToolSettings saved_airbrush;
    {
        paintman::RasterStrokeOptions options;int notifications=0;options.changed=[&]{++notifications;};
        check(options.active_tool()=="BRSH"&&options.brush_settings().width_px==30&&options.airbrush_settings().interval==25,"provider starts with typed constructor defaults");
        check(keys("Tool/BrushTool").isEmpty()&&keys("Tool/AirbrushTool").isEmpty(),"provider activation reads without writing settings");
        control<QSpinBox>(options,"raster-stroke-width-px")->setValue(47);
        control<QCheckBox>(options,"raster-stroke-pressure")->setChecked(true);
        control<QCheckBox>(options,"raster-stroke-sampling")->setChecked(true);
        control<QSpinBox>(options,"raster-stroke-sampling-level")->setValue(9);
        control<QComboBox>(options,"raster-stroke-pattern")->setCurrentIndex(0);
        control<QCheckBox>(options,"raster-stroke-mask")->setChecked(true);
        check(options.settings().width_px==47&&options.settings().pressure_on&&options.settings().sampling_on
            &&options.settings().sampling_level==9&&options.settings().pattern_raw==0&&options.settings().mask_mode_raw==1,"Brush controls update the runtime provider settings immediately");
        check(notifications==6&&keys("Tool/BrushTool").isEmpty(),"control changes notify without prematurely saving native provider state");
        const auto runtime=retas::configure_raster_stroke(options.settings(),retas::RasterStrokeTargetContext{});
        check(runtime.radius_pixels==23.5&&runtime.sampling_level==9&&runtime.pattern==retas::RasterStrokePattern::Square,"control outputs configure an executable runtime packet");
        for(std::uint32_t id=2501;id<=2526;++id){
            const bool supported=id==2502||id==2507||id==2509||id==2521||id==2522;
            check(int(options.option_state(id))==(supported?1:2),"Brush public query preserves native 1/2 support matrix including the2510 hole");
        }
        check(!options.execute_option(17406).legacy_result&&!options.execute_option(2510).changed,"provider rejects local IDs and the absent public command");
        check(options.execute_option(2502).changed&&options.brush_settings().pattern_raw==1,"public form command toggles raw pattern to circle");
        check(options.execute_option(2507).changed&&!options.brush_settings().sampling_on,"public sampling command routes into Brush memory");
        check(options.repeat_tool_shortcut().changed&&!options.brush_settings().mask_mode_raw,"repeating Brush toggles mask mode");
        control<QComboBox>(options,"raster-stroke-units")->setCurrentIndex(1);
        control<QDoubleSpinBox>(options,"raster-stroke-width-mm")->setValue(20);
        const auto boundary=options.execute_option(2521);check(boundary.legacy_result==1&&!boundary.changed,"width bound is handled without reporting a mutation");
        options.execute_option(2522);check(std::abs(options.brush_settings().width_mm-19.9)<1e-9&&options.brush_settings().width_px==47,"physical width shortcut changes only the selected unit");
        saved_brush=options.brush_settings();options.set_active_tool("ABRS");
        check(keys("Tool/BrushTool")==sorted({"PenWidthMm","PenWidthPx","SamplingOn","SamplingLevel","Pattern","PressureOn","MaskMode"}),"Brush deactivation persists exactly seven native fields");
        check(keys("Tool/AirbrushTool").isEmpty(),"new Airbrush activation does not save defaults early");
        control<QSpinBox>(options,"raster-stroke-hardness")->setValue(37);
        control<QSpinBox>(options,"raster-stroke-interval")->setValue(61);
        control<QCheckBox>(options,"raster-stroke-fade")->setChecked(true);
        control<QSpinBox>(options,"raster-stroke-fade-step")->setValue(42);
        control<QCheckBox>(options,"raster-stroke-opacity-pressure")->setChecked(true);
        control<QCheckBox>(options,"raster-stroke-repeat")->setChecked(true);
        check(options.settings().hardness==37&&options.settings().interval==61&&options.settings().fade_step==42
            &&options.settings().pressure_on_opacity&&options.settings().stationary_repeat,"Airbrush controls update independent output-affecting settings");
        check(!options.execute_option(2502).legacy_result&&!options.repeat_tool_shortcut().changed,"Airbrush rejects Brush form and repeated-shortcut mask actions");
        check(options.execute_option(2507).changed&&options.airbrush_settings().sampling_on,"Airbrush supports its native session-only sampling shortcut");
        options.execute_option(2509);saved_airbrush=options.airbrush_settings();
        options.set_active_tool("BRSH");
        check(keys("Tool/AirbrushTool")==sorted({"PenWidthMm","PenWidthPx","Hardness","Interval","FadeOn","FadeStep","PressureOn","PressureOnOpacity","AirbrushOn"}),"Airbrush deactivation persists exactly nine fields without sampling or internal modes");
        check(options.brush_settings().width_px==saved_brush.width_px&&options.brush_settings().pattern_raw==saved_brush.pattern_raw,"tool activation restores its independent provider");
        options.set_active_tool("ABRS");check(options.airbrush_settings().sampling_on,"activation preserves session-only sampling because it is absent from the save schema");
        options.set_active_tool("PNCL");check(int(options.option_state(2509))==2&&!options.execute_option(2509).changed,"inactive provider cannot consume Pencil commands");
    }
    {
        paintman::RasterStrokeOptions reopened;reopened.set_active_tool("ABRS");const auto settings=reopened.airbrush_settings();
        check(settings.hardness==saved_airbrush.hardness&&settings.interval==saved_airbrush.interval
            &&settings.fade_on&&settings.fade_step==42&&settings.pressure_on&&settings.pressure_on_opacity&&settings.stationary_repeat,"new provider reloads all saved Airbrush fields");
        check(!settings.sampling_on&&settings.sampling_level==4&&settings.pattern_raw==1&&settings.mask_mode_raw==0
            &&settings.writeback_mode_raw==1&&settings.auxiliary_54_raw==1,"session-only Airbrush fields reset to constructor defaults on a new instance");
        check(reopened.use_mm(),"shared unit preference reloads outside provider schemas");
    }
    {
        QSettings store;store.setValue("Tool/BrushTool/Pattern",-7);store.setValue("Tool/BrushTool/PenWidthMm","invalid");store.sync();
        paintman::RasterStrokeOptions options;check(options.brush_settings().pattern_raw==-7&&options.brush_settings().width_mm==3,"raw unknown pattern survives while invalid numeric text retains default");
        options.execute_option(2502);check(options.brush_settings().pattern_raw==1,"native form command maps every non1 raw pattern to1");
    }
    {
        QPointer<paintman::RasterStrokeOptions> options=new paintman::RasterStrokeOptions;
        options->changed=[&]{delete options.data();};
        const auto result=options->execute_option(2507);
        check(!options&&result.changed&&result.legacy_result==1,"changed callback may destroy the provider without later member access");
    }
    std::cout<<checks<<" raster stroke options checks passed\n";return 0;
}catch(const std::exception& error){std::cerr<<"after "<<checks<<" checks: "<<error.what()<<'\n';return 1;}}
