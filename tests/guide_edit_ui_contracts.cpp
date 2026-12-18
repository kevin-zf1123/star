#include "main_window.hpp"
#include "platform_paths.hpp"
#include <QAction>
#include <QApplication>
#include <QColorDialog>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
void mouse(paintman::Canvas* view,QEvent::Type type,QPointF point,Qt::MouseButton button=Qt::LeftButton,Qt::KeyboardModifiers modifiers=Qt::NoModifier){
    QMouseEvent event(type,point,view->mapToGlobal(point.toPoint()),type==QEvent::MouseMove?Qt::NoButton:button,
        type==QEvent::MouseButtonRelease?Qt::NoButton:button,modifiers);QApplication::sendEvent(view,&event);
}
void key(QWidget* view,int code,QString text={}){QKeyEvent event(QEvent::KeyPress,code,Qt::NoModifier,text);QApplication::sendEvent(view,&event);}
const auto red=retas::Pixel::rgba8(200,20,30);
struct Fixture {
    std::shared_ptr<retas::Document> owner=std::make_shared<retas::Document>(retas::make_document(200,160));
    std::unique_ptr<paintman::Canvas> view=std::make_unique<paintman::Canvas>(owner);
    std::vector<QString> errors;QPointF latest{72,80};
    Fixture(){owner->guide.records={{{50,0,144},1,0},{{70,0,144},0,0}};
        owner->data.active_plane()->raster->set_pixel(10,10,red);view->resize(222,182);view->set_view_transform(1,{});
        view->set_measure_visible(true);view->tool="SLOB";view->show();drain();view->error=[this](QString e){errors.push_back(e);};}
    void press(QPointF p={72,80}){latest=p;mouse(view.get(),QEvent::MouseButtonPress,p);}
    void move(QPointF p){latest=p;mouse(view.get(),QEvent::MouseMove,p);}
    void release(QPointF p){latest=p;mouse(view.get(),QEvent::MouseButtonRelease,p);}
    void release(){release(latest);}
    QImage image(){QImage result(view->size(),QImage::Format_ARGB32);view->render(&result);return result;}
};
void edit(){
    Fixture f;const auto original=f.owner->guide.records[0];const auto pixels=f.owner->data.composite();
    f.press({74,80});check(f.view->guide_edit_active()&&f.owner->guide.records[0].marker==1&&!f.owner->modified(),"nearby press marks one guide active without modifying history");
    check(f.image().pixelColor(72,80)==QColor(255,0,0),"active guide uses opaque native red");
    f.move({82,80});check(f.owner->guide.records[0].position==retas::Length{60,0,144},"SLOB writes the absolute mapped coordinate without preserving the hit offset");
    f.release({92,80});check(f.owner->guide.records[0]==retas::GuideRecord{{70,0,144},1,0}&&f.owner->can_undo()&&f.owner->modified(),"fresh release sample is moved before the single Modified commit");
    f.owner->undo();check(f.owner->guide.records[0]==original&&f.owner->modified()&&!f.owner->can_undo(),"Modified Undo restores Length while keeping the released marker and sticky dirty flag");
    f.owner->redo();check(f.owner->guide.records[0].position.value==70&&f.owner->data.composite().same_pixels(pixels)&&f.errors.empty(),"Guide redo preserves all artwork pixels");
    Fixture click;click.press();click.release();check(click.owner->guide.records[0].position.value==50&&!click.owner->can_undo()&&!click.owner->modified(),"same-point click only clears the transient marker");
    Fixture endpoint;endpoint.press();endpoint.release({100,80});check(endpoint.owner->guide.records[0].position.value==78&&endpoint.owner->can_undo(),"release-only displacement reaches the native final move path");
    Fixture orthogonal;orthogonal.press();orthogonal.move({72,85});orthogonal.release();
    check(orthogonal.owner->guide.records[0].position.value==50&&orthogonal.owner->can_undo(),"a different client point commits even if the relevant Length does not change");
    Fixture returned;returned.press();returned.move({90,80});returned.move({72,80});returned.release();
    check(returned.owner->guide.records[0].position.value==68&&returned.owner->can_undo(),"return to the original press skips updating and preserves the last non-press coordinate");
    Fixture miss;miss.press({120,120});miss.move({72,80});miss.release();
    check(miss.owner->guide.records[0].marker==0&&!miss.owner->can_undo()&&miss.owner->data.composite().same_pixels(pixels),"miss never starts editing or falls back to raster drawing");
}
void admission_and_release(){
    Fixture hidden;hidden.view->set_guide_visible(false);hidden.press();hidden.move({90,80});hidden.release();
    check(hidden.owner->guide.records[0].position.value==68&&hidden.owner->can_undo()&&!hidden.view->guide_visible,"hidden per-view Guide remains hittable when the shared gate is enabled");
    Fixture disabled;disabled.owner->guide.enabled=false;disabled.press();disabled.move({90,80});disabled.release();
    check(disabled.owner->guide.records[0].position.value==50&&!disabled.owner->can_undo(),"disabled support rejects Guide editing");
    Fixture uneditable;uneditable.owner->data.layers.clear();uneditable.press();uneditable.release({90,80});
    check(uneditable.owner->guide.records[0].position.value==68&&uneditable.owner->can_undo(),"Guide editing does not require an editable raster plane");
    for(bool horizontal:{false,true}){
        Fixture removed;removed.press(horizontal?QPointF(120,92):QPointF(72,80));removed.release(horizontal?QPointF(120,182):QPointF(222,80));
        check(removed.owner->guide.records.size()==1&&removed.owner->can_undo()&&removed.owner->modified(),"release beyond the selected axis removes one live guide");
        removed.owner->undo();const auto index=horizontal?1u:0u;
        check(removed.owner->guide.records.size()==2&&removed.owner->guide.records[index].marker==1,"Removed Undo reinserts the native press snapshot including active marker one");
        removed.owner->redo();check(removed.owner->guide.records.size()==1,"Removed Redo deletes the same slot");
        Fixture edge;edge.press(horizontal?QPointF(120,92):QPointF(72,80));edge.release(horizontal?QPointF(120,22):QPointF(22,80));
        check(edge.owner->guide.records.size()==2&&edge.owner->can_undo(),"left/top inclusive inside test precedes the strict axis removal check");
        Fixture kept;kept.owner->transact("redo sentinel",[](auto& data){data.active_plane()->raster->set_pixel(5,5,red);});kept.owner->undo();
        const auto generation=kept.owner->state_generation();kept.press(horizontal?QPointF(120,92):QPointF(72,80));kept.release(horizontal?QPointF(-1,120):QPointF(100,-1));
        check(kept.owner->guide.records[index].position.value==(horizontal?98:78)&&kept.owner->guide.records[index].marker==0&&!kept.owner->can_undo()&&kept.owner->can_redo()
            &&!kept.owner->modified()&&kept.owner->state_generation()==generation,"outside but axis-valid drop retains the live Length and existing redo without dirty/history");
    }
    Fixture marked;marked.owner->guide.records[1].marker=9;marked.press();marked.release({222,80});marked.owner->undo();
    check(marked.owner->guide.records.size()==3&&marked.owner->guide.records[0].marker==1&&marked.owner->guide.records[1].marker==9&&marked.owner->guide.records[2].marker==9,
        "native marker-bearing mode-zero capture includes premarked slots even when only the hit slot is removed");
    Fixture modifiers;modifiers.press();mouse(modifiers.view.get(),QEvent::MouseMove,{90,85},Qt::LeftButton,Qt::ShiftModifier|Qt::AltModifier);modifiers.release({90,85});
    check(modifiers.owner->guide.records[0].position.value==68,"SLOB move does not use Shift or Alt constraints");
    Fixture right;mouse(right.view.get(),QEvent::MouseButtonPress,{72,80},Qt::RightButton);right.move({90,80});
    check(!right.view->guide_edit_active()&&!right.owner->can_undo(),"right button does not start Guide editing");
}
void lifetime(){
    for(int reason=0;reason<7;++reason){
        Fixture f;const auto original=f.owner->guide.records[0];f.press();f.move({90,80});
        if(reason==0)key(f.view.get(),Qt::Key_Escape);
        if(reason==1)f.view->set_zoom(2);
        if(reason==2)f.view->set_measure_visible(false);
        if(reason==3){QEvent e(QEvent::UngrabMouse);QApplication::sendEvent(f.view.get(),&e);}
        if(reason==4){QEvent e(QEvent::FocusOut);QApplication::sendEvent(f.view.get(),&e);}
        if(reason==5){f.view->resize(230,190);drain();}
        if(reason==6)f.view.reset();
        check(f.owner->guide.records[0]==original&&!f.owner->can_undo()&&!f.owner->modified()&&(!f.view||f.view->document_handoff_ready()),"safe cancel restores the original typed Length and owned marker without touching history");
    }
    Fixture pixels;pixels.press();pixels.move({90,80});auto before=pixels.owner->data;pixels.owner->data.active_plane()->raster->set_pixel(20,20,red);pixels.owner->commit(before,"new pixels");pixels.view->cancel_gesture();
    check(pixels.owner->guide.records[0].position.value==50&&pixels.owner->data.active_plane()->raster->pixel(20,20)==red&&pixels.owner->can_undo(),"Guide rollback preserves unrelated newer pixel history");
    Fixture metadata;metadata.press();metadata.move({90,80});metadata.owner->guide.records[0].marker=7;metadata.view->cancel_gesture();
    check(metadata.owner->guide.records[0].position.value==50&&metadata.owner->guide.records[0].marker==7,"rollback preserves another writer's newer marker");
    Fixture rebound;auto replacement=std::make_shared<retas::Document>(retas::make_document(200,160));rebound.press();rebound.move({90,80});rebound.view->document=replacement;rebound.view->cancel_gesture();
    check(rebound.owner->guide.records[0].position.value==50&&replacement->guide.records.empty(),"rebound session restores its old owner only");
    for(int phase=0;phase<3;++phase){
        Fixture dying;const auto destroy=[&](QRect){dying.view.reset();};
        if(phase==0)dying.view->pixels_changed=destroy;dying.press();
        if(phase==1){dying.view->pixels_changed=destroy;dying.move({90,80});}
        if(phase==2){dying.view->pixels_changed=destroy;dying.release({90,80});}
        check(!dying.view&&dying.owner->guide.records[0].position.value==50&&dying.owner->guide.records[0].marker==0&&!dying.owner->can_undo(),"synchronous begin/move/final-move destruction rolls back the owned Guide");
    }
    Fixture committed;committed.press();committed.view->changed=[&]{if(committed.owner->can_undo())committed.view.reset();};committed.release({90,80});
    check(!committed.view&&committed.owner->guide.records[0].position.value==68&&committed.owner->can_undo(),"post-commit destruction retains the accepted edit");
    for(const auto* tool:{"HAND","ZOOM","SPUI"})for(bool throwing:{false,true})for(bool final_move:{false,true}){
        Fixture f;f.press();f.view->pixels_changed=[&](QRect){f.view->pixels_changed={};f.view->cancel_gesture();f.view->tool=tool;mouse(f.view.get(),QEvent::MouseButtonPress,{80,80});if(throwing)throw std::runtime_error("new session callback");};
        if(final_move)f.release({90,80});else f.move({90,80});
        check(f.owner->guide.records[0].position.value==50&&!f.view->document_handoff_ready()&&!f.owner->can_undo(),"new view session survives former Guide move/final-move callback return or exception");
        f.move({100,90});f.release({100,90});check(f.view->document_handoff_ready()&&f.errors.empty(),"callback-created view session still releases normally");
    }
}
void menu_and_color(){
    QTemporaryDir files;auto data=retas::make_document(200,160);data.active_plane()->raster->set_pixel(10,10,red);
    const auto path=files.filePath("guide.cel");retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));
    paintman::MainWindow window;window.show();drain();window.open_file(path);auto* canvas=window.active_canvas();canvas->setFocus();key(canvas,Qt::Key_Y,"y");key(canvas,Qt::Key_Y,"y");
    check(canvas->tool=="SLOB"&&window.findChild<QWidget*>("guide-tool-options"),"Y selects the dedicated object tool and its options");
    canvas->set_view_transform(1,{});canvas->document->guide.records={{{50,0,144},1,0}};
    const auto p=canvas->document_to_viewport().map(QPointF(50,40));mouse(canvas,QEvent::MouseButtonPress,p);
    key(canvas,Qt::Key_B,"b");key(canvas,Qt::Key_Delete);
    check(canvas->tool=="SLOB"&&canvas->guide_edit_active()&&canvas->document->data.active_plane()->raster->pixel(10,10)==red,"held SLOB consumes tool shortcuts and Delete without clearing raster content");
    QKeyEvent released(QEvent::KeyRelease,Qt::Key_B,Qt::NoModifier,"b");released.ignore();QApplication::sendEvent(canvas,&released);
    check(released.isAccepted()&&canvas->guide_edit_active(),"held SLOB consumes key-up as well as key-down");
    mouse(canvas,QEvent::MouseButtonRelease,p);auto* clear=window.findChild<QAction*>("EDIT_CLEAR");check(clear,"native global clear command exists");clear->trigger();
    check(!canvas->document->data.active_plane()->raster->pixel(10,10).a&&canvas->document->guide.records.size()==1,"idle SLOB keeps global EDIT_CLEAR in the raster domain");
    auto* button=window.findChild<QToolButton*>("guide-color");check(button,"GuideColor is configurable in the object tool options");
    constexpr std::uint64_t original=0xffff9aff560112ffull;paintman::Canvas::set_guide_color(original);
    bool handled=false;QTimer::singleShot(0,[&]{for(auto* w:QApplication::topLevelWidgets())if(auto* dialog=qobject_cast<QColorDialog*>(w)){handled=true;dialog->accept();}});button->click();
    check(handled&&paintman::Canvas::guide_color()==original,"accepting an unchanged swatch retains all native 64-bit preference low bytes");
    handled=false;QTimer::singleShot(0,[&]{for(auto* w:QApplication::topLevelWidgets())if(auto* dialog=qobject_cast<QColorDialog*>(w)){handled=true;dialog->setCurrentColor(QColor(22,44,66));dialog->accept();}});button->click();
    check(handled&&paintman::Canvas::guide_color()==0xffff42422c2c1616ull,"an actual 8-bit color edit expands each channel by 0x101 and persists it");
    Fixture f;check(f.image().pixelColor(72,80)==QColor(22,44,66),"new views restore saved GuideColor");
    paintman::Canvas::set_guide_color(original);check(f.image().pixelColor(72,80)==QColor(0x12,0x56,0x9a),"existing views redraw using native channel high bytes rather than divide-by-257");
    f.press();paintman::Canvas::set_guide_color(0xffff0000ffff0000ull);check(f.image().pixelColor(72,80)==QColor(255,0,0),"active red overrides custom normal color without altering that preference");
    f.release();check(f.image().pixelColor(72,80)==QColor(0,255,0)&&!f.owner->modified()&&!f.owner->can_undo(),"normal color returns after release without content history");
    for(bool delete_window:{false,true}){
        auto* host=new paintman::MainWindow;QPointer<paintman::MainWindow> alive(host);
        auto* control=host->findChild<QToolButton*>("guide-color");const auto saved=paintman::Canvas::guide_color();bool ran=false;
        QTimer::singleShot(0,[&]{for(auto* widget:QApplication::topLevelWidgets())if(auto* dialog=qobject_cast<QColorDialog*>(widget)){
            ran=true;
            if(delete_window)delete alive.data();
            else {dialog->setCurrentColor(QColor(90,80,70));delete control;dialog->accept();}
            return; // Parent deletion invalidates raw entries in the top-level snapshot.
        }});
        control->click();
        check(ran&&paintman::Canvas::guide_color()==saved&&(delete_window?!alive:bool(alive)),"deleting the color control or MainWindow inside the picker leaves the prior preference intact");
        delete alive.data();
    }
    paintman::Canvas::set_guide_color(0xffffc8c864640000ull);
}
}
int main(int argc,char** argv){QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);QStandardPaths::setTestModeEnabled(true);QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());QCoreApplication::setOrganizationName("PaintManGuideEditContracts");QCoreApplication::setApplicationName("GuideEdit");
    try{edit();admission_and_release();lifetime();menu_and_color();std::cout<<"PASS "<<checks<<" Guide edit UI contracts\n";return 0;}
    catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}}
