#include "main_window.hpp"
#include "options/raster_stroke_options.hpp"
#include "platform_paths.hpp"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScopeGuard>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
template<class T>T* find(QObject& owner,const char* name){auto* value=owner.findChild<T*>(name);check(value,"required stroke provider control exists");return value;}
QAction* tool(paintman::MainWindow& window,const char* tag){
    for(auto* action:window.findChildren<QAction*>())if(action->data().toString()==tag)return action;
    throw std::runtime_error("stroke tool QAction is missing");
}
void command(paintman::MainWindow& window,const char* id){
    auto* action=find<QAction>(window,id);check(action->isEnabled(),(std::string("stroke provider command is enabled: ")+id).c_str());action->trigger();
}
void key(paintman::Canvas& canvas,int code,const char* text){
    canvas.setFocus();drain();QKeyEvent event(QEvent::KeyPress,code,Qt::NoModifier,QString::fromLatin1(text));QApplication::sendEvent(&canvas,&event);
}
void mouse(paintman::Canvas& canvas,QEvent::Type type,QPointF point){
    const auto p=canvas.document_to_viewport().map(point);
    QMouseEvent event(type,p,p,p,Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(&canvas,&event);
}
void dab(paintman::Canvas& canvas){mouse(canvas,QEvent::MouseButtonPress,{30,24});mouse(canvas,QEvent::MouseButtonRelease,{30,24});}
int ink(const retas::Raster& raster){int count=0;for(int y=0;y<raster.height;++y)for(int x=0;x<raster.width;++x)if(raster.pixel(x,y).a)++count;return count;}
void defaults(){
    QSettings settings;settings.clear();settings.setValue("PrefInfo/UseMmForTool",0);
    settings.setValue("Tool/BrushTool/PenWidthPx",3);settings.setValue("Tool/BrushTool/PenWidthMm",1.1);
    settings.setValue("Tool/BrushTool/PressureOn",0);settings.setValue("Tool/BrushTool/SamplingOn",0);
    settings.setValue("Tool/BrushTool/Pattern",0);settings.setValue("Tool/BrushTool/MaskMode",0);
    settings.setValue("Tool/AirbrushTool/PenWidthPx",7);settings.setValue("Tool/AirbrushTool/PenWidthMm",2.2);
    settings.setValue("Tool/AirbrushTool/PressureOn",0);settings.setValue("Tool/AirbrushTool/PressureOnOpacity",0);
    settings.setValue("Tool/AirbrushTool/Hardness",100);settings.setValue("Tool/AirbrushTool/Interval",25);
    settings.setValue("Tool/AirbrushTool/FadeOn",0);settings.setValue("Tool/AirbrushTool/AirbrushOn",0);settings.sync();
}
void production(const QString& seed,const QString& output,int depth){
    defaults();paintman::MainWindow window;window.show();window.activateWindow();window.open_file(seed);drain();
    auto* canvas=window.active_canvas();check(canvas,"stroke provider fixture opens a production Canvas");
    const auto owner=canvas->document;int errors=0;canvas->error=[&](QString){++errors;};canvas->set_view_transform(1,{});
    auto* provider=dynamic_cast<paintman::RasterStrokeOptions*>(find<QWidget>(window,"raster-stroke-options"));check(provider,"typed raster stroke provider is installed");
    auto* width=find<QSpinBox>(*provider,"raster-stroke-width-px");auto* mm=find<QDoubleSpinBox>(*provider,"raster-stroke-width-mm");
    auto* pressure=find<QCheckBox>(*provider,"raster-stroke-pressure");auto* units=find<QComboBox>(*provider,"raster-stroke-units");
    auto generation=owner->state_generation();
    key(*canvas,Qt::Key_B,"b");
    check(canvas->tool=="BRSH"&&tool(window,"BRSH")->isChecked()&&provider->active_tool()=="BRSH"
        &&find<QTabWidget>(window,"tool-options-tabs")->currentWidget()==provider,"B activates Brush and its actual provider panel");
    width->setValue(5);
    check(canvas->brush_tool_settings.width_px==5&&provider->brush_settings().width_px==5,"panel Brush width is immediately published into the Canvas runtime packet");
    command(window,"SHORTCUT_TOOLOPTION_PLUS_LINESIZE");
    check(width->value()==6&&canvas->brush_tool_settings.width_px==6,"public width increment reaches the active Brush provider");
    command(window,"SHORTCUT_TOOLOPTION_MINUS_LINESIZE");command(window,"SHORTCUT_TOOLOPTION_TOGGLE_PRESSUREON");
    check(width->value()==5&&pressure->isChecked()&&canvas->brush_tool_settings.pressure_on,"public width decrement and pressure toggle publish real Brush settings");
    command(window,"SHORTCUT_TOOLOPTION_TOGGLE_PRESSUREON");
    key(*canvas,Qt::Key_A,"a");
    check(canvas->tool=="ABRS"&&provider->active_tool()=="ABRS"&&width->value()==7,"A selects the independent Airbrush parameter bank");
    width->setValue(9);command(window,"SHORTCUT_TOOLOPTION_PLUS_LINESIZE");command(window,"SHORTCUT_TOOLOPTION_TOGGLE_PRESSUREON");
    check(canvas->airbrush_tool_settings.width_px==10&&canvas->airbrush_tool_settings.pressure_on
        &&canvas->brush_tool_settings.width_px==5&&!canvas->brush_tool_settings.pressure_on,"Airbrush public parameters do not mutate the Brush bank");
    command(window,"SHORTCUT_TOOLOPTION_TOGGLE_PRESSUREON");
    key(*canvas,Qt::Key_B,"b");
    check(width->value()==5&&canvas->airbrush_tool_settings.width_px==10,"reactivating Brush restores its own persisted bank");
    {QSettings settings;check(settings.value("Tool/BrushTool/PenWidthPx").toInt()==5&&settings.value("Tool/AirbrushTool/PenWidthPx").toInt()==10,
        "deactivation persists separate Brush and Airbrush settings namespaces");}
    units->setCurrentIndex(1);mm->setValue(1.4);
    check(provider->use_mm()&&canvas->fill_settings.use_mm_for_tools!=0&&find<QComboBox>(window,"fill-tool-units")->currentIndex()==1
        &&std::abs(canvas->brush_tool_settings.width_mm-1.4)<1e-9,"Brush unit changes synchronize the global tool unit and actual physical width packet");
    command(window,"SHORTCUT_TOOLOPTION_PLUS_LINESIZE");
    check(std::abs(canvas->brush_tool_settings.width_mm-1.5)<1e-9&&canvas->brush_tool_settings.width_px==5,
        "public width increment in millimeters leaves the pixel width bank unchanged");
    find<QComboBox>(window,"fill-tool-units")->setCurrentIndex(0);
    check(!provider->use_mm()&&units->currentIndex()==0&&canvas->fill_settings.use_mm_for_tools==0,"global fill-unit changes synchronize back into Brush");
    key(*canvas,Qt::Key_P,"p");const auto brush_width=canvas->brush_tool_settings.width_px;
    check(canvas->tool=="PNCL"&&!provider->isEnabled()&&!find<QAction>(window,"SHORTCUT_TOOLOPTION_PLUS_LINESIZE")->isEnabled()
        &&!find<QAction>(window,"SHORTCUT_TOOLOPTION_TOGGLE_PRESSUREON")->isEnabled(),"Pencil exposes no writable Brush options or public width/pressure commands");
    find<QAction>(window,"SHORTCUT_TOOLOPTION_PLUS_LINESIZE")->trigger();
    check(canvas->brush_tool_settings.width_px==brush_width,"disabled Pencil width action cannot change the retained Brush bank");
    {QSettings settings;settings.setValue("Tool/BrushTool/PenWidthPx",13);settings.sync();}
    key(*canvas,Qt::Key_B,"b");
    check(width->value()==13&&canvas->brush_tool_settings.width_px==13,"reactivating Brush publishes newly loaded saved settings to Canvas");
    key(*canvas,Qt::Key_B,"b");
    check(provider->brush_settings().mask_mode_raw==1&&canvas->brush_tool_settings.mask_mode_raw==1,"repeated B publishes Brush mask mode");
    dab(*canvas);
    check(errors==0&&canvas->document_handoff_ready()&&owner->can_undo()&&ink(*owner->data.active_plane()->raster)>0,
        "Brush mask mode paints matching captured background through production provider");
    owner->undo();canvas->refresh();
    errors=0;
    key(*canvas,Qt::Key_B,"b");
    check(provider->brush_settings().mask_mode_raw==0&&canvas->brush_tool_settings.mask_mode_raw==0,"repeated B toggles the mask mode back without replacing tools");
    auto* sampling=find<QCheckBox>(*provider,"raster-stroke-sampling");sampling->setChecked(true);dab(*canvas);
    check(errors==0&&canvas->document_handoff_ready()&&owner->can_undo()&&ink(*owner->data.active_plane()->raster)>0,
        "sampled Brush provider commits a curve-backed raster stroke");
    owner->undo();canvas->refresh();generation=owner->state_generation();
    sampling->setChecked(false);errors=0;
    command(window,"WINDOW_NEWCELWINDOW");drain();auto* peer=window.active_canvas();
    check(peer&&peer!=canvas&&peer->document==owner&&peer->brush_tool_settings.width_px==13&&peer->airbrush_tool_settings.width_px==10,
        "new Canvas receives both current provider banks");
    peer->error=[&](QString){++errors;};
    check(owner->state_generation()==generation&&!owner->can_undo()&&!owner->modified(),"provider editing and tool switching create no content history or dirty state");
    canvas->options.color=retas::Pixel::rgba8(220,20,30);canvas->use_alpha=true;
    tool(window,"LCOL")->trigger();
    find<QComboBox>(window,"line-color-units")->setCurrentIndex(1);
    key(*canvas,Qt::Key_B,"b");
    check(provider->use_mm()&&units->currentIndex()==1&&canvas->fill_settings.use_mm_for_tools!=0
        &&peer->fill_settings.use_mm_for_tools!=0,"LineColor unit control synchronizes the Brush panel and both Canvas runtime units");
    mm->setValue(0.2);const auto retained_pixels=canvas->brush_tool_settings.width_px;
    command(window,"SHORTCUT_TOOLOPTION_PLUS_LINESIZE");
    check(std::abs(mm->value()-0.3)<1e-9&&std::abs(canvas->brush_tool_settings.width_mm-0.3)<1e-9
        &&canvas->brush_tool_settings.width_px==retained_pixels,"after LineColor selects millimeters public plus changes only the Brush millimeter bank");
    command(window,"SHORTCUT_TOOLOPTION_MINUS_LINESIZE");
    check(std::abs(mm->value()-0.2)<1e-9&&std::abs(canvas->brush_tool_settings.width_mm-0.2)<1e-9
        &&canvas->brush_tool_settings.width_px==retained_pixels,"public minus remains in the synchronized millimeter bank");
    check(owner->state_generation()==generation&&!owner->can_undo(),"LineColor-to-Brush parameter synchronization creates no content history");
    canvas->set_view_transform(1,{});dab(*canvas);
    const auto physical_ink=ink(*owner->data.active_plane()->raster);
    check(errors==0&&physical_ink>0&&physical_ink<=9&&retained_pixels==13,
        "actual Brush stroke uses 0.2 mm at 144 DPI rather than the retained 13-pixel width");
    owner->undo();canvas->refresh();
    check(!owner->can_undo()&&ink(*owner->data.active_plane()->raster)==0,"physical-unit regression stroke has one undo boundary");
    tool(window,"LCOL")->trigger();find<QComboBox>(window,"line-color-units")->setCurrentIndex(0);key(*canvas,Qt::Key_B,"b");
    check(!provider->use_mm()&&units->currentIndex()==0&&canvas->fill_settings.use_mm_for_tools==0,
        "LineColor can also restore Brush and Canvas to pixel units");
    for(const auto* tag:{"BRSH","ABRS"}){
        tool(window,tag)->trigger();canvas->setFocus();drain();canvas->set_view_transform(1,{});
        width->setValue(3);pressure->setChecked(false);
        const auto before=owner->state_generation();dab(*canvas);const auto narrow=ink(*owner->data.active_plane()->raster);
        check(errors==0&&narrow>0&&owner->modified()&&owner->can_undo()&&owner->state_generation()==before+1,
            "production stroke consumes the provider and publishes one real history step");
        owner->undo();canvas->refresh();
        check(!owner->can_undo()&&ink(*owner->data.active_plane()->raster)==0,"one Undo removes the complete production stroke");
        const auto parameter_generation=owner->state_generation();width->setValue(11);
        check(owner->state_generation()==parameter_generation&&owner->can_redo(),"width change preserves the stroke redo tail without adding history");
        dab(*canvas);const auto wide=ink(*owner->data.active_plane()->raster);
        check(errors==0&&wide>narrow&&owner->can_undo()&&!owner->can_redo(),"larger panel width produces a larger actual footprint and replaces redo with one new stroke");
        const auto raster=*owner->data.active_plane()->raster;owner->save(paintman::native_path(output));
        const auto loaded=retas::decode_cel(retas::read_file(paintman::native_path(output)));
        check(!owner->modified()&&loaded.active_plane()->raster->depth==depth&&loaded.active_plane()->raster->same_pixels(raster),
            "production stroke save and reopen preserve target depth and all painted pixels");
        owner->undo();canvas->refresh();check(!owner->can_undo()&&ink(*owner->data.active_plane()->raster)==0,"saved production stroke remains a single undo boundary");
    }
}
}
int main(int argc,char** argv){
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);
    app.setOrganizationName("PaintManContractTests");app.setApplicationName("RasterStrokeProviderUi");QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir temp;if(!temp.isValid())return 1;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    const auto config=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);QDir().mkpath(config);
    const auto cleanup=qScopeGuard([&]{QFile::remove(config+"/shortcut.rac");});
    try{
        retas::write_file_atomic(paintman::native_path(config+"/shortcut.rac"),retas::encode_shortcuts(retas::default_shortcuts()));
        for(int depth:{32,64}){
            auto data=retas::make_document(64,48,depth);data.layers[0].common.flags[2]=1;data.active_plane()->common.flags[2]=1;
            const auto seed=temp.filePath(QString("stroke-%1.cel").arg(depth));retas::write_file_atomic(paintman::native_path(seed),retas::encode_cel(data));
            production(seed,temp.filePath(QString("stroke-saved-%1.cel").arg(depth)),depth);
        }
        std::cout<<checks<<" raster stroke provider UI checks passed\n";return 0;
    }catch(const std::exception& error){std::cerr<<"after "<<checks<<" checks: "<<error.what()<<'\n';return 1;}
}
