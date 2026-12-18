#include "options/filter_tool_options.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QPushButton>
#include <QSettings>
#include <QKeyEvent>
#include <QWheelEvent>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
namespace {
int checks{};
void check(bool result,const char* message){++checks;if(!result)throw std::runtime_error(message);}
template<class T>T* control(QObject& owner,const QString& name){auto* result=owner.findChild<T*>(name);check(result,"filter tool control exists");return result;}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("FilterToolOptions");QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir temporary;if(!temporary.isValid())return 1;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temporary.path());
    try{
        using retas::FilterToolKind;using paintman::FilterToolOptions;
        QSettings().setValue("Tool/BrushTool/PenWidthPx",91);QSettings().setValue("Tool/LineColorTool/PenWidthPx",73);
        retas::FilterToolSettings blur_saved,dust_saved;
        {
            FilterToolOptions blur(FilterToolKind::Blur),dust(FilterToolKind::Dust);blur.show();dust.show();QApplication::processEvents();
            check(blur.settings()==retas::default_filter_tool_settings(FilterToolKind::Blur)&&dust.settings()==retas::default_filter_tool_settings(FilterToolKind::Dust),"new Blur and Dust providers load separate original defaults");
            int blur_changes{},dust_changes{},unit_changes{};blur.changed=[&]{++blur_changes;};dust.changed=[&]{++dust_changes;};
            blur.units_changed=[&](bool mm){++unit_changes;dust.set_use_mm(mm);};dust.units_changed=[&](bool mm){++unit_changes;blur.set_use_mm(mm);};
            control<QSpinBox>(blur,"blur-tool-width-px")->setValue(41);control<QSpinBox>(blur,"blur-tool-size-px")->setValue(7);
            control<QSpinBox>(dust,"dust-tool-width-px")->setValue(53);control<QSpinBox>(dust,"dust-tool-size-px")->setValue(3);
            check(blur.settings().range.pen_width_px==41&&blur.settings().size_px==7&&dust.settings().range.pen_width_px==53&&dust.settings().size_px==3,"range width and operation size remain independent across providers");
            check(blur_changes==2&&dust_changes==2,"each parameter edit publishes once to its own provider");
            control<QComboBox>(blur,"blur-tool-units")->setCurrentIndex(1);
            check(control<QComboBox>(dust,"dust-tool-units")->currentIndex()==1&&QSettings().value("PrefInfo/UseMmForTool").toInt()==1&&unit_changes==1,"unit callback synchronizes the other page without a feedback loop");
            control<QDoubleSpinBox>(blur,"blur-tool-size-mm")->setValue(1.7);control<QDoubleSpinBox>(dust,"dust-tool-size-mm")->setValue(0.7);
            check(blur.settings().size_px==7&&dust.settings().size_px==3,"millimeter operation sizes never overwrite pixel channels");
            control<QComboBox>(dust,"dust-tool-units")->setCurrentIndex(0);check(control<QComboBox>(blur,"blur-tool-units")->currentIndex()==0&&unit_changes==2,"units synchronize in both directions");
            for(auto* options:{&blur,&dust}){
                const QString prefix=options==&blur?"blur-tool":"dust-tool";
                auto* mode=control<QComboBox>(*options,prefix+"-form");check(mode->count()==4,"all four filter range modes are available");
                for(int index=1;index<4;++index){mode->setCurrentIndex(index);check(!control<QSpinBox>(*options,prefix+"-width-px")->isEnabled()&&!control<QCheckBox>(*options,prefix+"-pressure")->isEnabled()&&!control<QCheckBox>(*options,prefix+"-sync")->isEnabled()&&control<QSpinBox>(*options,prefix+"-size-px")->isEnabled(),"extent and polygon modes disable only freehand range controls");}
                mode->setCurrentIndex(0);check(control<QSpinBox>(*options,prefix+"-width-px")->isEnabled()&&control<QCheckBox>(*options,prefix+"-pressure")->isEnabled(),"freehand restores range controls");
            }
            for(auto* options:{&blur,&dust}){
                const auto operation_px=options->settings().size_px;const auto operation_mm=options->settings().size_mm;const auto range_before=options->settings().range;
                for(int index=1;index<=4;++index){const auto result=options->execute_option(2502);check(result.handled&&result.applied&&options->settings().range.pen_type==index%4,"public form option cycles four modes");}
                options->execute_option(2509);options->execute_option(2513);check(options->settings().range.pressure_on==1&&options->settings().range.sync_view_scale==1,"public pressure and sync affect provider range only");
                options->set_use_mm(false);options->execute_option(2521);check(options->settings().range.pen_width_px==range_before.pen_width_px+1,"pixel size option increments range width");
                options->set_use_mm(true);options->execute_option(2522);check(std::abs(options->settings().range.pen_width_mm-range_before.pen_width_mm+0.1)<1e-9,"metric size option decrements range width");options->set_use_mm(false);
                check(options->settings().size_px==operation_px&&options->settings().size_mm==operation_mm,"public line size options never modify operation size");
                const auto stable=options->settings();const auto unsupported=options->execute_option(2501);check(options->option_state(2501)==2&&!unsupported.handled&&options->settings()==stable,"unrelated option cannot cycle Dust type or another provider");
            }
            control<QComboBox>(dust,"dust-tool-type")->setCurrentIndex(2);check(dust.settings().dust_type==2,"Dust target selector writes its own original field");
            auto raw=blur.settings();raw.range.pen_type=99;raw.range.pen_width_px=-13;raw.range.pressure_on=-7;raw.range.sync_view_scale=5;raw.size_px=-19;blur.set_settings(raw);
            control<QDoubleSpinBox>(blur,"blur-tool-size-mm")->setValue(2.1);blur.set_use_mm(true);blur.set_use_mm(false);
            check(blur.settings().range.pen_type==99&&blur.settings().range.pen_width_px==-13&&blur.settings().range.pressure_on==-7&&blur.settings().range.sync_view_scale==5&&blur.settings().size_px==-19,"unrelated editing and presentation preserve raw invalid profile fields");
            auto raw_dust=dust.settings();raw_dust.dust_type=99;dust.set_settings(raw_dust);control<QSpinBox>(dust,"dust-tool-width-px")->setValue(54);
            check(dust.settings().dust_type==99,"unrelated Dust edit preserves unknown operation type");
            blur_saved=blur.settings();dust_saved=dust.settings();
            check(QSettings().value("Tool/BrushTool/PenWidthPx").toInt()==91&&QSettings().value("Tool/LineColorTool/PenWidthPx").toInt()==73,"filter providers do not write Brush or LineColor preferences");
            check(!QSettings().contains("Tool/BlurTool/DustType")&&!QSettings().contains("Tool/DustTool/BlurSizePx"),"operation fields stay within their original provider groups");
        }
        {
            FilterToolOptions blur(FilterToolKind::Blur),dust(FilterToolKind::Dust);check(blur.settings()==blur_saved&&dust.settings()==dust_saved,"restart preserves independent original and raw fields");
            control<QPushButton>(blur,"blur-tool-defaults")->click();check(blur.settings()==retas::default_filter_tool_settings(FilterToolKind::Blur)&&dust.settings()==dust_saved,"Blur defaults do not reset Dust");
            control<QPushButton>(dust,"dust-tool-defaults")->click();check(dust.settings()==retas::default_filter_tool_settings(FilterToolKind::Dust),"Dust restores its own defaults");
            control<QSpinBox>(blur,"blur-tool-size-px")->setValue(101);control<QSpinBox>(dust,"dust-tool-size-px")->setValue(21);control<QDoubleSpinBox>(blur,"blur-tool-size-mm")->setValue(10.1);control<QDoubleSpinBox>(dust,"dust-tool-size-mm")->setValue(2.1);
            check(blur.settings().size_px==100&&dust.settings().size_px==20&&blur.settings().size_mm==10.0&&dust.settings().size_mm==2.0,"operation editors clamp at distinct original Blur and Dust limits");
            auto* spinner=control<QSpinBox>(blur,"blur-tool-size-px");
            const auto press=[](QWidget* widget,int code,Qt::KeyboardModifiers mods=Qt::NoModifier){QKeyEvent e(QEvent::KeyPress,code,mods);QApplication::sendEvent(widget,&e);};
            const auto wheel=[](QWidget* widget,int delta,Qt::KeyboardModifiers mods=Qt::NoModifier){QWheelEvent e(QPointF(5,5),QPointF(widget->mapToGlobal(QPoint(5,5))),QPoint{},QPoint(0,delta),Qt::NoButton,mods,Qt::NoScrollPhase,false);QApplication::sendEvent(widget,&e);};
            spinner->setValue(13);wheel(spinner,120,Qt::ShiftModifier);check(blur.settings().size_px==20,"Shift wheel aligns operation size upward instead of adding ten");
            press(spinner,Qt::Key_PageDown);check(blur.settings().size_px==10,"PageDown from an aligned value advances to the preceding multiple");
            press(spinner,Qt::Key_Up,Qt::ShiftModifier);check(blur.settings().size_px==11,"Shift Up remains one ordinary numeric tick");wheel(spinner,-120);check(blur.settings().size_px==10,"ordinary wheel applies one negative tick");
            press(spinner,Qt::Key_PageDown);check(blur.settings().size_px==1,"aligned large step clamps only after calculating its target");
            // Valid tools have positive limits. Widen this test-only editor to
            // verify the recovered signed alignment before restoring its range.
            spinner->setRange(-100,100);spinner->setValue(-13);press(spinner,Qt::Key_PageUp);check(blur.settings().size_px==-10,"negative large positive step uses ceiling alignment");
            spinner->setValue(-13);wheel(spinner,-120,Qt::ShiftModifier);check(blur.settings().size_px==-20,"negative large negative step uses floor alignment");spinner->setRange(1,100);
            auto* metric=control<QDoubleSpinBox>(blur,"blur-tool-size-mm");metric->setValue(1.3);press(metric,Qt::Key_PageUp);check(blur.settings().size_mm==2.0,"metric large step aligns tenth units to a whole millimeter");
            press(metric,Qt::Key_Down,Qt::ShiftModifier);check(std::abs(blur.settings().size_mm-1.9)<1e-9,"metric Shift Down remains one tenth millimeter");
            auto* range_metric=control<QDoubleSpinBox>(blur,"blur-tool-width-mm");range_metric->setValue(3.3);wheel(range_metric,120,Qt::ShiftModifier);check(blur.settings().range.pen_width_mm==4.0&&range_metric->decimals()==1,"inherited range spinner shares original one-digit large-step behavior");
            auto boundary=blur.settings();boundary.range.pen_width_px=std::numeric_limits<std::int32_t>::max();blur.set_settings(boundary);blur.set_use_mm(false);check(blur.execute_option(2521).applied&&blur.settings().range.pen_width_px==200,"max raw pixel width clamps without signed overflow");
            const auto limited=blur.execute_option(2521);check(limited.handled&&!limited.applied,"width at upper bound remains a handled no-op");
            boundary.range.pen_width_mm=std::numeric_limits<double>::quiet_NaN();blur.set_settings(boundary);blur.set_use_mm(true);const auto invalid=blur.execute_option(2521);check(invalid.handled&&!invalid.applied&&std::isnan(blur.settings().range.pen_width_mm),"nonfinite active width is rejected without rewriting raw profile");

        }
        std::cout<<checks<<" filter tool options checks passed\n";
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}
}
