#include "options/eraser_options.hpp"
#include "options/stylos_pen_options.hpp"
#include "options/geometry_tool_options.hpp"
#include "preference_settings.hpp"
#include <QLineEdit>
#include <QKeyEvent>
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
template<class T> T* control(QObject& widget,const char* name){auto* result=widget.findChild<T*>(name);check(result,"control exists");return result;}
QStringList keys(){QSettings s;s.beginGroup("Tool/EraserTool");auto result=s.childKeys();result.sort();return result;}
}
static void type_width(QDoubleSpinBox& box,const QString& text){
    auto* editor=box.findChild<QLineEdit*>();check(editor!=nullptr,"width field has an editor");editor->selectAll();
    for(auto ch:text){
        const int key=ch=='.'?Qt::Key_Period:int(Qt::Key_0)+ch.digitValue();
        QKeyEvent down(QEvent::KeyPress,key,Qt::NoModifier,QString(ch));QApplication::sendEvent(&box,&down);
    }
    QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);QApplication::sendEvent(&box,&enter);
}
static void pen_preset_dimensions(){
    using retas::StylosInputPlatform;
    for(auto platform:{StylosInputPlatform::Win32,StylosInputPlatform::MacI386}){
        QSettings().clear();paintman::PreferenceSettings prefs;
        const bool win=platform==StylosInputPlatform::Win32;
        prefs.setValue("PrefInfo/UseMmForTool",1);
        const std::array<double,3> raw{.254,.637,.813},formatted{.25,.64,.81};
        for(int i=0;i<3;++i){
            const auto suffix="-"+QString::number(i);
            prefs.setValue("Tool/PenTool/PenWidthMm"+suffix,raw[i]);
            prefs.setValue("Tool/PenTool/InLengthMm"+suffix,1.237);
            prefs.setValue("Tool/PenTool/OutLengthMm"+suffix,2.876);
        }
        std::unique_ptr<QWidget> panel(paintman::create_stylos_pen_options(
            [&](bool metric){prefs.setValue("PrefInfo/UseMmForTool",int(metric));},[]{},platform));
        check(paintman::current_stylos_pen_settings().width_mm==raw[0],"creating an inactive pen panel preserves the preference");
        auto* bank=control<QComboBox>(*panel,"stylos-pen-profile");
        auto* units=control<QComboBox>(*panel,"stylos-pen-units");
        auto* width=control<QDoubleSpinBox>(*panel,"stylos-pen-width-mm");
        auto* inlet=control<QDoubleSpinBox>(*panel,"stylos-pen-in-mm");
        paintman::refresh_stylos_pen_units(panel.get());
        for(int i=0;i<3;++i){
            if(i)check(prefs.value("Tool/PenTool/PenWidthMm-"+QString::number(i)).toDouble()==raw[i],"unselected bank retains its width");
            bank->setCurrentIndex(i);
            const auto pen=paintman::current_stylos_pen_settings();
            check(pen.width_mm==(win?formatted[i]:raw[i])&&pen.in_mm==(win?1.2:1.237)&&pen.out_mm==(win?2.9:2.876),
                "the visible bank binds width and both taper lengths with their respective resolutions");
            check(!inlet->isEnabled()&&inlet->text().contains("1.2")&&width->singleStep()==.01,"disabled taper still displays tenths");
        }
        prefs.setValue("Tool/PenTool/DirectDraw-2",1);paintman::refresh_stylos_pen_units(panel.get());
        check(!control<QCheckBox>(*panel,"stylos-pen-magnet")->isEnabled(),"Direct Draw disables the magnet checkbox");
        paintman::execute_stylos_pen_option(panel.get(),2508);
        check(paintman::current_stylos_pen_settings().magnet,"shortcut changes the stored toggle during Direct Draw");
        type_width(*width,".813");check(paintman::current_stylos_pen_settings().width_mm==.813,"direct pen width edit retains valid extra digits");
        units->setCurrentIndex(0);bank->setCurrentIndex(0);bank->setCurrentIndex(2);
        check(paintman::current_stylos_pen_settings().width_mm==.813,"switching banks in pixels preserves manual millimeter precision");
        units->setCurrentIndex(1);check(paintman::current_stylos_pen_settings().width_mm==(win?.81:.813),"switching back to metric binds the active pen bank");
    }
    QSettings().clear();
}
static void original_display_widths(){
    for(auto platform:{retas::StylosInputPlatform::Win32,retas::StylosInputPlatform::MacI386}){
        const bool win=platform==retas::StylosInputPlatform::Win32;
        QSettings().clear();paintman::PreferenceSettings saved;
        saved.setValue("Tool/LineTool/PenWidthMm",.254);saved.setValue("Tool/EraserTool/PenWidthMm-0",.508);
        saved.setValue("Tool/LineTool/InLengthMm",1.237);saved.setValue("Tool/LineTool/OutLengthMm",2.876);
        saved.setValue("Tool/LineTool/InOn",0);saved.setValue("Tool/LineTool/OutOn",0);
        saved.setValue("PrefInfo/UseMmForTool",0);
        paintman::GeometryToolOptions line;line.set_active_tool("SLRC");line.set_stylos_mode(true,platform);
        line.set_active_tool("CURV");
        check(line.line_settings().pen_width_mm==.254&&line.line_settings().in_length_mm==1.237&&
              line.line_settings().out_length_mm==2.876,"pixel mode retains physical width and both taper lengths");
        line.set_use_mm(true);auto* box=control<QDoubleSpinBox>(line,"geometry-PenWidthMm-line");
        check(box->text().contains("0.25")&&box->minimum()==.01&&box->singleStep()==.01,"Stylos Line displays hundredths of a millimeter");
        check(line.line_settings().pen_width_mm==(win?.25:.254),"Line dialog applies the host display notification");
        auto* inlet=control<QDoubleSpinBox>(line,"geometry-InLengthMm-line");
        auto* outlet=control<QDoubleSpinBox>(line,"geometry-OutLengthMm-line");
        check(!inlet->isEnabled()&&!outlet->isEnabled()&&inlet->text().contains("1.2")&&outlet->text().contains("2.9")&&
              line.line_settings().in_length_mm==(win?1.2:1.237)&&line.line_settings().out_length_mm==(win?2.9:2.876),
              "the active Line and Curve palette binds disabled metric taper fields to the host display precision");
        line.execute_option(2505);type_width(*inlet,"1.237");
        check(line.line_settings().in_length_mm==1.237,"a typed inlet length keeps its extra digits until a field refresh");
        type_width(*box,".254");check(line.line_settings().pen_width_mm==.254,"typed Line precision survives Return");
        if(win){
            line.execute_option(2521);check(line.line_settings().pen_width_mm==.26,"Line increment adds .01 then refreshes");
            type_width(*box,".254");box->stepUp();
            check(line.line_settings().pen_width_mm==.26,"Win32 width step refreshes the displayed precision");
        }
        paintman::EraserOptions erase;erase.set_stylos_mode(true,platform);erase.set_use_mm(false);erase.set_active(true);
        check(erase.settings().width_mm==.508,"pixel eraser preserves the loaded millimeter width");
        erase.set_use_mm(true);box=control<QDoubleSpinBox>(erase,"eraser-width-mm");
        check(box->text().contains("0.5")&&erase.settings().width_mm==(win?.5:.508),"Eraser tenths bind the host-specific live width");
        type_width(*box,".508");check(erase.settings().width_mm==.508,"typed Eraser precision survives Return");
        if(win){
            erase.execute_option(2521);check(erase.settings().width_mm==.6,"Eraser increment adds .1 then refreshes");
            type_width(*box,".508");box->stepUp();
            check(erase.settings().width_mm==.6,"Win32 width step refreshes the displayed precision");
        }
        erase.set_active(false);
    }
    QSettings().clear();
}
int main(int argc,char** argv){QApplication app(argc,argv);try{
    QTemporaryDir directory;check(directory.isValid(),"isolated settings directory");QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,directory.path());QCoreApplication::setOrganizationName("retas-eraser-contracts");QCoreApplication::setApplicationName("provider");QSettings{}.clear();
    pen_preset_dimensions();
    original_display_widths();
    {
        paintman::EraserOptions options;check(!options.active()&&!options.isEnabled(),"provider initially inactive");
        check(!options.execute_option(2502).legacy_result,"inactive gate");options.set_active(true);int notifications=0;options.changed=[&]{++notifications;};
        const auto defaults=options.settings();check(defaults.width_px==30&&defaults.width_mm==3&&!defaults.pressure_on&&!defaults.sync_view_scale&&defaults.pattern_raw==1&&defaults.vector_eraser_type==0,"native six field defaults");
        check(keys().isEmpty(),"activation does not persist");
        for(std::uint32_t id=2501;id<=2526;++id){const bool supported=id==2501||id==2502||id==2504||id==2509||id==2513||id==2521||id==2522;check(int(options.option_state(id))==(supported?1:2),"exact public query matrix");}
        check(!options.execute_option(17401).legacy_result&&!options.execute_option(2510).changed,"local IDs and public hole rejected");
        check(options.execute_option(2501).legacy_result==1&&!options.repeat_tool_shortcut().changed&&notifications==0,"single set cycle is handled no-op");
        options.execute_option(2502);check(options.settings().pressure_on&&options.settings().pattern_raw==1,"public form lowers to native pressure local17401");
        options.execute_option(2509);check(options.settings().sync_view_scale,"public pressure lowers to native sync local17408");
        options.execute_option(2513);check(options.settings().pattern_raw==0,"public sync lowers to native pattern local17412");
        for(int expected:{2,1,0}){options.execute_option(2504);check(options.settings().vector_eraser_type==expected,"Point Trim Whole reverse cycle");}
        control<QSpinBox>(options,"eraser-width-px")->setValue(47);
        control<QDoubleSpinBox>(options,"eraser-width-mm")->setValue(7.2);
        control<QComboBox>(options,"eraser-vector-type")->setCurrentIndex(1);
        check(options.settings().width_px==47&&options.settings().width_mm==7.2&&options.settings().vector_eraser_type==2,"widget parameter route");
        options.execute_option(2521);check(options.settings().width_px==48&&options.settings().width_mm==7.2,"pixel shortcut only updates current unit");
        control<QComboBox>(options,"eraser-units")->setCurrentIndex(1);options.execute_option(2522);
        check(std::abs(options.settings().width_mm-7.1)<1e-9&&options.settings().width_px==48&&QSettings{}.value("PrefInfo/UseMmForTool").toInt()==1,"millimeter shortcut and shared units preference");
        auto settings=options.settings();settings.width_mm=20;options.set_settings(settings);const auto bound=options.execute_option(2521);check(bound.legacy_result==1&&!bound.changed,"width maximum handled no mutation");
        check(keys().isEmpty(),"controls do not persist early");options.set_active(false);
        QStringList expected{"CurrentSet","PenWidthMm-0","PenWidthPx-0","PressureOn-0","SyncViewScale-0","VecEraserType-0","Pattern-0"};expected.sort();check(keys()==expected,"deactivation saves exactly one profile and seven keys");
        check(QSettings{}.value("Tool/EraserTool/CurrentSet").toInt()==0,"compatibility set remains zero");
        QSettings{}.setValue("Tool/EraserTool/PenWidthPx-0",63);options.set_active(true);check(options.settings().width_px==63,"reactivation reloads provider");
    }
    {
        paintman::EraserOptions options;options.set_active(true);check(options.use_mm()&&options.settings().width_mm==20&&options.settings().width_px==63&&options.settings().pressure_on&&options.settings().sync_view_scale&&options.settings().vector_eraser_type==2,"reopened settings match saved fields");
        check(!options.findChild<QSpinBox*>("eraser-hardness")&&!options.findChild<QSpinBox*>("eraser-opacity"),"no unsupported hardness or opacity controls");
        options.set_active(false);QSettings{}.setValue("Tool/EraserTool/CurrentSet",7);QSettings{}.setValue("Tool/EraserTool/PenWidthPx-7",192);QSettings{}.setValue("Tool/EraserTool/PenWidthMm-0","bad");QSettings{}.setValue("Tool/EraserTool/Pattern-0",-7);
        options.set_active(true);check(options.settings().width_px==63&&options.settings().width_mm==3&&options.settings().pattern_raw==-7,"only set0 loads, invalid number defaults and raw pattern survives");options.execute_option(2513);check(options.settings().pattern_raw==0,"native boolean pattern toggle normalizes nonzero raw");
    }
    {
        QPointer<paintman::EraserOptions> options=new paintman::EraserOptions;options->set_active(true);options->changed=[&]{delete options.data();};
        const auto result=options->execute_option(2502);check(!options&&result.legacy_result==1&&result.changed,"callback destruction safe");
    }
    {
        QSettings{}.clear();
        paintman::EraserOptions options;options.set_stylos_mode(true);options.set_active(true);
        auto* profile=control<QComboBox>(options,"eraser-profile");
        auto* width=control<QSpinBox>(options,"eraser-width-px");
        width->setValue(8);
        check(options.repeat_tool_shortcut().changed&&profile->currentIndex()==1&&options.settings().width_px==30,
            "Stylos E cycles to the other independent eraser");
        width->setValue(18);
        auto unknown=options.settings();unknown.pattern_raw=2;options.set_settings(unknown);
        options.execute_option(2502);check(options.settings().pattern_raw==1,"Stylos switches unknown raw shape to circle");
        options.execute_option(2502);options.execute_option(2509);options.execute_option(2513);
        check(options.settings().pattern_raw==0&&options.settings().pressure_on&&options.settings().sync_view_scale,
            "Stylos maps shape, pressure and sync to its own command handlers");
        profile->setCurrentIndex(0);
        check(options.settings().width_px==8&&options.settings().pattern_raw==1&&!options.settings().pressure_on,
            "set zero retains its earlier edits");
        profile->setCurrentIndex(1);options.set_active(false);
        paintman::EraserOptions reopened;reopened.set_stylos_mode(true);reopened.set_active(true);
        check(reopened.settings().width_px==18&&reopened.settings().pattern_raw==0&&reopened.settings().sync_view_scale,
            "reopening restores set one and its fields");
        reopened.set_stylos_mode(false);check(reopened.settings().width_px==8,"PaintMan uses its single set zero");
        reopened.set_stylos_mode(true);check(reopened.settings().width_px==18,"host switch preserves selected Stylos eraser");
    }
    std::cout<<checks<<" eraser options checks passed\n";return 0;
}catch(const std::exception& error){std::cerr<<"after "<<checks<<" checks: "<<error.what()<<'\n';return 1;}}
