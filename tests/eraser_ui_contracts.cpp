#include "main_window.hpp"
#include "options/eraser_options.hpp"
#include "dialogs/filter_dialog.hpp"
#include "platform_paths.hpp"
#include "retas/fill.hpp"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointingDevice>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTabletEvent>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <cmath>
#include <exception>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
template<class T>T* find(QObject& owner,const char* name){auto* item=owner.findChild<T*>(name);check(item,"eraser production control exists");return item;}
void key(paintman::Canvas& canvas,int code,const char* text){canvas.setFocus();drain();QKeyEvent event(QEvent::KeyPress,code,Qt::NoModifier,QString::fromLatin1(text));QApplication::sendEvent(&canvas,&event);}
void command(paintman::MainWindow& window,std::uint32_t id){
    for(auto* action:window.findChildren<QAction*>())if(retas::command_id(action->objectName().toStdString())==id){
        const auto* canvas=window.active_canvas();
        const auto message=std::string("eraser public option command is enabled: id=")+std::to_string(id)
            +", active tool="+(canvas?canvas->tool:"<no canvas>");
        check(action->isEnabled(),message.c_str());action->trigger();return;
    }throw std::runtime_error("eraser public option QAction is missing");
}
void tool(paintman::MainWindow& window,const char* tag){for(auto* action:window.findChildren<QAction*>())if(action->data().toString()==tag){action->trigger();return;}throw std::runtime_error("eraser peer tool is missing");}
void mouse(paintman::Canvas& canvas,QEvent::Type type,QPointF point,Qt::KeyboardModifiers modifiers=Qt::NoModifier){
    const auto p=canvas.document_to_viewport().map(point);QMouseEvent event(type,p,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,modifiers);QApplication::sendEvent(&canvas,&event);
}
void click(paintman::Canvas& canvas,QPointF point={20.9,10.9},Qt::KeyboardModifiers modifiers=Qt::NoModifier){mouse(canvas,QEvent::MouseButtonPress,point,modifiers);mouse(canvas,QEvent::MouseButtonRelease,point,modifiers);}
void tablet(paintman::Canvas& canvas,QPointingDevice& pen,QEvent::Type type,double pressure){
    const auto p=canvas.document_to_viewport().map(QPointF(20.9,10.9));
    QTabletEvent event(type,&pen,p,p,pressure,0,0,0,0,0,Qt::NoModifier,type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton,
        type==QEvent::TabletRelease?Qt::NoButton:Qt::LeftButton);QApplication::sendEvent(&canvas,&event);
}
int erased(const retas::Raster& raster){int result=0;for(int y=0;y<raster.height;++y)for(int x=0;x<raster.width;++x)if(!raster.pixel(x,y).a)++result;return result;}
void fractional_origin(const QTemporaryDir& temp,int depth){
    QSettings settings;settings.clear();settings.setValue("PrefInfo/UseMmForTool",0);settings.sync();
    const auto color=depth==64?retas::Pixel{0x1234,0x5678,0x9abc,65535}:retas::Pixel::rgba8(18,86,154);
    auto data=retas::make_document(32,32,depth);data.layers[0].common.x=10;data.layers[0].common.y=10;
    retas::fill_rectangle(*data.active_plane()->raster,{0,0,32,32},color);
    const auto path=temp.filePath(QString("eraser-fractional-origin-%1.cel").arg(depth));
    retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));
    paintman::MainWindow window;window.show();window.open_file(path);drain();
    auto* canvas=window.active_canvas();check(canvas,"fractional Eraser fixture opens a real Canvas");
    int errors=0;canvas->error=[&](QString){++errors;};canvas->set_view_transform(1,{});tool(window,"ERAS");
    auto* provider=find<QWidget>(window,"eraser-options");
    find<QComboBox>(*provider,"eraser-units")->setCurrentIndex(0);
    auto* width=find<QSpinBox>(*provider,"eraser-width-px");width->setValue(1);
    auto* pattern=find<QComboBox>(*provider,"eraser-pattern");pattern->setCurrentIndex(pattern->findData(0));
    find<QCheckBox>(*provider,"eraser-pressure")->setChecked(false);
    find<QCheckBox>(*provider,"eraser-sync-view-scale")->setChecked(false);
    const auto owner=canvas->document;const auto baseline=*owner->data.active_plane()->raster;
    check(canvas->eraser_tool_settings.pattern_raw==0&&canvas->eraser_tool_settings.width_px==1,
        "fractional coordinate regression uses the production one-pixel square Eraser");
    const auto undo=[&]{owner->undo();canvas->refresh();check(!owner->can_undo()&&owner->can_redo()
        &&owner->data.active_plane()->raster->same_pixels(baseline)&&owner->data.layers[0].common.x==10
        &&owner->data.layers[0].common.y==10,"fractional Eraser Undo restores exact source pixels and owner origin");};
    // QMouseEvent receives QPointF through mouse(); no QPoint conversion is
    // allowed here. These values are away from binary floating-point grid ties.
    // Native endpoint conversion is trunc(floor(local * 16) / 16), not floor(local).
    auto generation=owner->state_generation();
    mouse(*canvas,QEvent::MouseButtonPress,{9.9,12.9});
    check(owner->state_generation()==generation&&owner->data.active_plane()->raster->same_pixels(baseline),
        "negative fractional Eraser press leaves source and generation unchanged");
    mouse(*canvas,QEvent::MouseButtonRelease,{9.9,12.9});
    check(errors==0&&owner->state_generation()==generation+1&&owner->can_undo()
        &&erased(*owner->data.active_plane()->raster)==1&&owner->data.active_plane()->raster->pixel(0,2)==retas::Pixel{}
        &&owner->data.active_plane()->raster->pixel(1,2)==color,
        "local approximately -0.1 snaps to -2/16 then truncates to zero and erases source x0");undo();
    generation=owner->state_generation();click(*canvas,{9.001,12.9});
    check(errors==0&&canvas->document_handoff_ready()&&owner->state_generation()==generation
        &&!owner->can_undo()&&owner->can_redo()&&owner->data.active_plane()->raster->same_pixels(baseline),
        "local approximately -0.999 snaps to -16/16 and one-pixel square stays outside without history");
    generation=owner->state_generation();click(*canvas,{11.99,12.9});
    check(errors==0&&owner->state_generation()==generation+1&&erased(*owner->data.active_plane()->raster)==1
        &&owner->data.active_plane()->raster->pixel(1,2)==retas::Pixel{}&&owner->data.active_plane()->raster->pixel(0,2)==color,
        "local approximately 1.99 truncates its sixteenth-grid coordinate to source x1");undo();
    width->setValue(3);generation=owner->state_generation();click(*canvas,{8.99,12.9});
    check(errors==0&&canvas->document_handoff_ready()&&owner->state_generation()==generation+1
        &&erased(*owner->data.active_plane()->raster)==3&&owner->data.active_plane()->raster->pixel(0,1)==retas::Pixel{}
        &&owner->data.active_plane()->raster->pixel(0,2)==retas::Pixel{}&&owner->data.active_plane()->raster->pixel(0,3)==retas::Pixel{}
        &&owner->data.active_plane()->raster->pixel(1,2)==color,
        "local approximately -1.01 snaps to -17/16 then truncates to -1 so diameter3 reaches only source x0");undo();
}
void production(const QTemporaryDir& temp,int depth){
    QSettings settings;settings.clear();settings.setValue("PrefInfo/UseMmForTool",0);settings.setValue("Tool/EraserTool/PenWidthPx-0",3);settings.sync();
    const auto color=depth==64?retas::Pixel{0x1234,0x5678,0x9abc,65535}:retas::Pixel::rgba8(18,86,154);
    auto data=retas::make_document(48,32,depth);retas::fill_rectangle(*data.active_plane()->raster,{0,0,48,32},color);
    const auto path=temp.filePath(QString("eraser-%1.cel").arg(depth));retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));
    int errors=0;paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();check(canvas,"eraser fixture opens a real Canvas");
    canvas->error=[&](QString){++errors;};const auto owner=canvas->document;canvas->set_view_transform(1,{});
    key(*canvas,Qt::Key_E,"e");auto* provider=dynamic_cast<paintman::EraserOptions*>(find<QWidget>(window,"eraser-options"));
    check(provider&&provider->active()&&canvas->tool=="ERAS"&&find<QTabWidget>(window,"tool-options-tabs")->currentWidget()==provider,"E activates the production Eraser provider tab");
    auto* width=find<QSpinBox>(*provider,"eraser-width-px");auto* pressure=find<QCheckBox>(*provider,"eraser-pressure");
    auto* sync=find<QCheckBox>(*provider,"eraser-sync-view-scale");auto* pattern=find<QComboBox>(*provider,"eraser-pattern");
    width->setValue(3);command(window,2521);check(canvas->eraser_tool_settings.width_px==4,"public plus routes into real Eraser width");command(window,2522);
    command(window,2502);check(pressure->isChecked()&&canvas->eraser_tool_settings.pressure_on,"numeric public pressure option reaches Eraser despite its canonical alias");command(window,2502);
    command(window,2504);check(canvas->eraser_tool_settings.vector_eraser_type==2,"public VecType cycle reaches the provider");
    const auto generation=owner->state_generation();key(*canvas,Qt::Key_E,"e");
    check(owner->state_generation()==generation&&!owner->can_undo()&&canvas->eraser_tool_settings.width_px==3,"repeated E one-set cycle and parameter changes create no history");
    const auto baseline=*owner->data.active_plane()->raster;
    const auto undo=[&]{owner->undo();canvas->refresh();check(!owner->can_undo()&&owner->data.active_plane()->raster->same_pixels(baseline),"one Undo restores exact original pixels");};
    click(*canvas);
    check(errors==0&&erased(*owner->data.active_plane()->raster)==5&&owner->data.active_plane()->raster->pixel(20,10)==retas::Pixel{}
        &&owner->data.active_plane()->raster->pixel(19,9)==color,"diameter3 circle clears the exact five-pixel cross at floored input coordinates with nonzero VecType");
    const auto circular=*owner->data.active_plane()->raster;undo();owner->redo();canvas->refresh();
    check(owner->data.active_plane()->raster->same_pixels(circular),"Eraser Redo restores canonical transparent-white pixel values");
    const auto saved=temp.filePath(QString("eraser-saved-%1.cel").arg(depth));owner->save(paintman::native_path(saved));
    const auto reopened=retas::decode_cel(retas::read_file(paintman::native_path(saved)));
    check(!owner->modified()&&reopened.active_plane()->raster->depth==depth&&reopened.active_plane()->raster->same_pixels(circular),"real CEL save/reopen retains exact32/64 erase and untouched color bytes");undo();
    command(window,2513);check(canvas->eraser_tool_settings.pattern_raw==0,"public pattern option selects square");click(*canvas);
    check(erased(*owner->data.active_plane()->raster)==9&&owner->data.active_plane()->raster->pixel(19,9)==retas::Pixel{},"diameter3 square clears all nine pixels");undo();
    pattern->setCurrentIndex(0);width->setValue(12);click(*canvas,{20.9,10.9},Qt::AltModifier);
    check(erased(*owner->data.active_plane()->raster)==5&&owner->data.active_plane()->raster->pixel(22,10)==color,"Alt quarters the actual diameter12 eraser to diameter3");undo();
    width->setValue(6);command(window,2509);check(sync->isChecked()&&canvas->eraser_tool_settings.sync_view_scale,"public sync option reaches Eraser view scaling");canvas->set_view_transform(2,{});click(*canvas);
    check(erased(*owner->data.active_plane()->raster)==5,"2x view-scale sync halves diameter6 to the same five-pixel circle");undo();canvas->set_view_transform(1,{});sync->setChecked(false);
    tool(window,"LCOL");find<QComboBox>(window,"line-color-units")->setCurrentIndex(1);key(*canvas,Qt::Key_E,"e");
    find<QDoubleSpinBox>(*provider,"eraser-width-mm")->setValue(0.2);const auto pixel_bank=canvas->eraser_tool_settings.width_px;command(window,2521);
    check(provider->use_mm()&&canvas->fill_settings.use_mm_for_tools!=0&&canvas->eraser_tool_settings.width_px==pixel_bank,
        "legacy LineColor units synchronize Eraser panel, public command bank and Canvas runtime");
    command(window,2522);click(*canvas);
    check(erased(*owner->data.active_plane()->raster)>0&&erased(*owner->data.active_plane()->raster)<=4
        &&owner->data.active_plane()->raster->pixel(22,10)==color,"actual Eraser consumes0.2mm instead of its retained pixel width");undo();
    find<QComboBox>(*provider,"eraser-units")->setCurrentIndex(0);width->setValue(7);
    auto mask=std::make_shared<retas::BinaryMask>(48,32);mask->set(20,10);mask->set(22,10);
    owner->set_region_selection({retas::SelectionLayerState::Mask,{20,10,3,1},{-1,0},mask,{48,32}});canvas->refresh();click(*canvas,{20,10});
    check(erased(*owner->data.active_plane()->raster)==2&&owner->data.active_plane()->raster->pixel(19,10)==retas::Pixel{}
        &&owner->data.active_plane()->raster->pixel(21,10)==retas::Pixel{}&&owner->data.active_plane()->raster->pixel(20,10)==color,"translated mask allows two erase pixels and retains its hole");undo();
    owner->set_region_selection(retas::cleared_selection());canvas->refresh();width->setValue(3);
    const auto private_generation=owner->state_generation();mouse(*canvas,QEvent::MouseButtonPress,{10,10});
    check(owner->data.active_plane()->raster->same_pixels(baseline)&&owner->state_generation()==private_generation,"Eraser press writes no document pixels");
    mouse(*canvas,QEvent::MouseMove,{15,10});
    check(!canvas->document_handoff_ready()&&owner->data.active_plane()->raster->same_pixels(baseline)&&!owner->can_undo()
        &&qAlpha(canvas->display_cache().pixel(10,10))==0,"Eraser move exposes private preview only");
    canvas->cancel_gesture();
    check(canvas->document_handoff_ready()&&owner->data.active_plane()->raster->same_pixels(baseline)&&!owner->can_undo()
        &&qAlpha(canvas->display_cache().pixel(10,10))>0,"cancel restores display without content or history publication");
    width->setValue(20);mouse(*canvas,QEvent::MouseButtonPress,{15,10});mouse(*canvas,QEvent::MouseMove,{16,10});mouse(*canvas,QEvent::MouseButtonRelease,{17,10});
    check(owner->data.active_plane()->raster->pixel(25,10)==retas::Pixel{}&&owner->data.active_plane()->raster->pixel(26,10)==color,
        "each ERAS input pair restarts spacing and stamps its own origin on release");undo();
    width->setValue(8);pressure->setChecked(true);
    QPointingDevice pen("eraser contract pen",43,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,1);
    tablet(*canvas,pen,QEvent::TabletPress,0.25);tablet(*canvas,pen,QEvent::TabletMove,1.0);
    check(owner->data.active_plane()->raster->same_pixels(baseline)&&qAlpha(canvas->display_cache().pixel(22,10))>0,"same-point low-pressure pair is preview-only and does not yet erase the wider edge");
    tablet(*canvas,pen,QEvent::TabletRelease,0.0);
    check(owner->data.active_plane()->raster->pixel(22,10)==retas::Pixel{}&&owner->can_undo()&&canvas->document_handoff_ready(),
        "same-point tablet move reseeds pressure so release consumes the new full-width sample");undo();pressure->setChecked(false);
    mouse(*canvas,QEvent::MouseButtonPress,{10,10});mouse(*canvas,QEvent::MouseMove,{15,10});
    const auto newer=retas::Pixel::rgba8(1,2,3);owner->transact("newer target edit",[&](auto& changed){changed.active_plane()->raster->set_pixel(0,0,newer);});
    const auto newer_generation=owner->state_generation();const int old_errors=errors;mouse(*canvas,QEvent::MouseButtonRelease,{17,10});
    check(errors>old_errors&&canvas->document_handoff_ready()&&owner->state_generation()==newer_generation
        &&owner->data.active_plane()->raster->pixel(0,0)==newer&&owner->data.active_plane()->raster->pixel(10,10)==color,
        "stale Eraser release rejects target mutation without overwriting the newer edit or publishing scratch");undo();
    width->setValue(3);owner->data.layers[0].planes[0].common.flags[2]=1;
    auto sibling=owner->data.layers[0].planes[0];sibling.common.flags[1]=1;sibling.common.flags[2]=1;
    owner->data.layers[0].planes.push_back(sibling);canvas->refresh();
    const auto gate_generation=owner->state_generation();int gate_errors=errors;click(*canvas);
    check(errors==gate_errors&&owner->state_generation()>gate_generation&&owner->can_undo()
        &&erased(*owner->data.layers[0].planes[0].raster)>0&&owner->data.layers[0].planes[0].raster->same_pixels(*owner->data.layers[0].planes[1].raster),
        "Eraser clears both selected planes in one history transaction");undo();
    owner->data.layers[0].planes[1].common.flags[2]=0;gate_errors=errors;click(*canvas);
    check(errors==gate_errors&&erased(*owner->data.layers[0].planes[0].raster)==5
        &&owner->data.layers[0].planes[1].raster->same_pixels(baseline),"unselected visible sibling permits the current plane's direct Eraser path");undo();
    owner->data.layers[0].planes[0].common.flags[2]=0;owner->data.layers[0].planes[1].common.flags[2]=1;
    gate_errors=errors;const auto switched_generation=owner->state_generation();click(*canvas);
    check(errors==gate_errors&&owner->state_generation()>switched_generation&&owner->can_undo()
        &&owner->data.layers[0].planes[0].raster->same_pixels(baseline)&&erased(*owner->data.layers[0].planes[1].raster)==5,
        "unique selected sibling is erased while the unselected current plane stays unchanged");undo();
    owner->data.layers[0].planes.pop_back();owner->data.layers[0].planes[0].common.flags[2]=1;canvas->refresh();

    find<QComboBox>(*provider,"eraser-units")->setCurrentIndex(0);width->setValue(12);tool(window,"PNCL");
    bool dialog_entered=false;std::exception_ptr dialog_failure;
    QTimer::singleShot(0,&window,[&]{
        auto* dialog=dynamic_cast<paintman::FilterDialog*>(QApplication::activeModalWidget());
        try{
            check(dialog,"unit regression opens the actual Gaussian FilterDialog");dialog_entered=true;
            find<QComboBox>(*dialog,"filter-gaussian-unit")->setCurrentIndex(0);
            find<QDoubleSpinBox>(*dialog,"filter-gaussian-mm")->setValue(0);
            auto* buttons=dialog->findChild<QDialogButtonBox*>();check(buttons,"Gaussian acceptance buttons exist");buttons->button(QDialogButtonBox::Ok)->click();
        }catch(...){dialog_failure=std::current_exception();if(dialog)dialog->reject();}
    });
    auto* gaussian=find<QAction>(window,"FILTER_BLUR_GAUSS");check(gaussian->isEnabled(),"Gaussian menu accepts the ordinary raster fixture");gaussian->trigger();
    if(dialog_failure)std::rethrow_exception(dialog_failure);check(dialog_entered,"Gaussian unit dialog was accepted");drain();
    // Exercise the actual toolbar action here: the preceding modal dialog
    // owns focus restoration, while keyboard E is independently tested above.
    tool(window,"ERAS");
    check(window.active_canvas()==canvas&&canvas->tool=="ERAS"&&provider->active()
        &&find<QTabWidget>(window,"tool-options-tabs")->currentWidget()==provider,
        "Gaussian return activates the real Eraser toolbar action and provider before public option dispatch");
    auto* physical_width=find<QDoubleSpinBox>(*provider,"eraser-width-mm");physical_width->setValue(0.2);const auto old_pixel_width=canvas->eraser_tool_settings.width_px;
    command(window,2521);
    check(provider->use_mm()&&find<QComboBox>(*provider,"eraser-units")->currentIndex()==1&&canvas->fill_settings.use_mm_for_tools!=0
        &&std::abs(canvas->eraser_tool_settings.width_mm-0.3)<1e-9&&canvas->eraser_tool_settings.width_px==old_pixel_width,
        "accepted Gaussian metric unit switches Eraser public plus to millimeters without changing its pixel width");
    command(window,2522);gate_errors=errors;click(*canvas);
    check(errors==gate_errors&&erased(*owner->data.active_plane()->raster)>0&&erased(*owner->data.active_plane()->raster)<=4
        &&owner->data.active_plane()->raster->pixel(22,10)==color,"actual Eraser stroke uses the Gaussian-accepted metric unit rather than retained diameter12 pixels");
    owner->undo();canvas->refresh();check(owner->can_undo()&&owner->data.active_plane()->raster->same_pixels(baseline),"Eraser Undo restores pixels while retaining prior zero-radius Gaussian history");
    undo();
}
}
int main(int argc,char** argv){
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("EraserUi");
    QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;if(!temp.isValid())return 1;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    const auto config=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);QDir().mkpath(config);const auto cleanup=qScopeGuard([&]{QFile::remove(config+"/shortcut.rac");});
    try{retas::write_file_atomic(paintman::native_path(config+"/shortcut.rac"),retas::encode_shortcuts(retas::default_shortcuts()));
        for(int depth:{32,64}){production(temp,depth);fractional_origin(temp,depth);}std::cout<<checks<<" eraser UI checks passed\n";return 0;
    }catch(const std::exception& error){std::cerr<<"after "<<checks<<" checks: "<<error.what()<<'\n';return 1;}
}
