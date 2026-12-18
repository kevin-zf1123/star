#include "main_window.hpp"
#include "platform_paths.hpp"
#include <QAction>
#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
bool close(QPointF a,QPointF b){return std::abs(a.x()-b.x())<1e-9&&std::abs(a.y()-b.y())<1e-9;}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
void mouse(paintman::Canvas* view,QEvent::Type type,QPointF point,Qt::MouseButton button=Qt::LeftButton,Qt::KeyboardModifiers modifiers=Qt::NoModifier){
    QMouseEvent event(type,point,view->mapToGlobal(point.toPoint()),type==QEvent::MouseMove?Qt::NoButton:button,
        type==QEvent::MouseButtonRelease?Qt::NoButton:button,modifiers);QApplication::sendEvent(view,&event);
}
void key(paintman::Canvas* view,int value){QKeyEvent event(QEvent::KeyPress,value,Qt::NoModifier);QApplication::sendEvent(view,&event);}
struct Fixture {
    std::shared_ptr<retas::Document> owner=std::make_shared<retas::Document>(retas::make_document(200,160));
    std::unique_ptr<paintman::Canvas> view=std::make_unique<paintman::Canvas>(owner);
    std::vector<QString> errors;
    Fixture(){view->resize(222,182);view->set_view_transform(1,{});view->set_measure_visible(true);view->show();drain();
        view->error=[this](QString message){errors.push_back(message);};}
    void press(QPointF p={8,80}){mouse(view.get(),QEvent::MouseButtonPress,p);}
    void move(QPointF p={80,90}){mouse(view.get(),QEvent::MouseMove,p);}
    void release(QPointF p={100,100}){mouse(view.get(),QEvent::MouseButtonRelease,p);}
};
void creation(){
    Fixture f;f.view->set_guide_visible(false);f.owner->guide.enabled=false;
    f.press();check(!f.view->document_handoff_ready()&&f.owner->guide.records.empty()&&!f.view->guide_visible&&!f.owner->guide.enabled,"press only arms without appending or revealing");
    f.move();check(f.owner->guide.records==std::vector<retas::GuideRecord>{{{58,0,144},1,0}},"left ruler first move creates a vertical pixel Length with marker zero");
    check(f.view->guide_visible&&f.owner->guide.enabled&&!f.owner->modified()&&!f.owner->can_undo(),"first move reveals without dirty/history publication");
    f.release({120,-500});check(f.owner->guide.records.front().position.value==58&&f.owner->modified()&&f.owner->can_undo()&&f.view->document_handoff_ready(),"release validates only X and commits last move instead of resampling");
    f.owner->undo();check(f.owner->guide.records.empty()&&f.owner->modified(),"create Undo removes the record and retains native sticky dirty state");
    f.owner->redo();check(f.owner->guide.records.front().position.value==58&&f.errors.empty(),"create Redo restores the lazy captured record");
    Fixture click;click.view->set_guide_visible(false);click.owner->guide.enabled=false;click.press();click.release();
    check(click.owner->guide.records.empty()&&!click.owner->can_undo()&&!click.view->guide_visible&&!click.owner->guide.enabled&&click.view->document_handoff_ready(),"no-move release neither creates nor reveals");
    Fixture same;same.press({8,80});same.move({8,80});same.release({100,100});
    check(same.owner->guide.records.front().position.value==-14&&same.owner->can_undo(),"a delivered move at the press position still creates a negative document guide");
    Fixture continuous;continuous.view->set_view_transform(2,{});continuous.press();continuous.move({524288,90});continuous.release();
    check(continuous.owner->guide.records.front().position.value==262183,"Guide uses continuous native mapping rather than LYMV integer multiply wrapping");
    for(const auto point:{QPointF(80,8),QPointF(8,8),QPointF(222,80),QPointF(80,182)}){
        Fixture top;top.press(point);top.move({80,90});top.release({-500,100});
        check(top.owner->guide.records==std::vector<retas::GuideRecord>{{{68,0,144},0,0}},"top and unconsumed corner/outside positions default to a horizontal guide");
    }
    Fixture right;mouse(right.view.get(),QEvent::MouseButtonPress,{8,80},Qt::RightButton);right.move();
    mouse(right.view.get(),QEvent::MouseButtonRelease,{100,100},Qt::RightButton);
    check(right.owner->guide.records.empty()&&right.view->document_handoff_ready(),"right button cannot arm direct Guide creation");
    Fixture dbl;mouse(dbl.view.get(),QEvent::MouseButtonDblClick,{8,80});dbl.move();dbl.release();
    check(dbl.owner->guide.records.size()==1&&dbl.owner->can_undo(),"left double-click uses the same direct begin route");
    for(const auto* tool:{"HAND","ZOOM","SPUI","LYMV","BKT ","LCOL"}){
        Fixture any;any.view->tool=tool;any.owner->data.layers.clear();
        any.press();mouse(any.view.get(),QEvent::MouseMove,{80,90},Qt::LeftButton,Qt::AltModifier|Qt::ShiftModifier);any.release();
        check(any.owner->guide.records.front()==retas::GuideRecord{{58,0,144},1,0}&&any.owner->can_undo(),"view-level ruler input bypasses current tool, plane editability and modifiers");
    }
}
void release_and_gate(){
    for(int orientation:{0,1})for(int bound:{22,23,orientation?222:182}){
        Fixture f;f.press(orientation?QPointF(8,80):QPointF(80,8));f.move();
        f.release(orientation?QPointF(bound,-999):QPointF(-999,bound));
        const bool accepted=bound==23;
        check(f.owner->guide.records.size()==std::size_t(accepted)&&f.owner->can_undo()==accepted&&f.owner->modified()==accepted,"release uses strict raw perpendicular endpoints and deletes invalid live records");
    }
    for(bool visible:{false,true})for(bool enabled:{false,true}){
        Fixture f;f.view->guide_visible=visible;f.owner->guide.enabled=enabled;f.press();f.move();
        check(f.view->guide_visible&&f.owner->guide.enabled==(enabled||!visible),"first append only calls reveal when the retained view flag was false");
        f.release({22,90});check(f.owner->guide.records.empty()&&f.view->guide_visible&&f.owner->guide.enabled==(enabled||!visible),"invalid release preserves the first-move reveal side effect");
    }
    Fixture hidden;hidden.owner->guide.enabled=false;hidden.press();hidden.move();hidden.release();
    check(hidden.owner->can_undo()&&!hidden.owner->guide.enabled,"gate false with view true still commits a hidden guide");
    hidden.owner->undo();check(hidden.owner->guide.enabled,"history replay independently enables the shared Guide gate");
    Fixture right;right.press();right.move();mouse(right.view.get(),QEvent::MouseButtonRelease,{22,80},Qt::RightButton);
    check(!right.view->document_handoff_ready()&&right.owner->guide.records.size()==1,"right release does not consume the held left Guide session");right.release();
}
void cancellation(){
    for(int reason=0;reason<8;++reason){
        Fixture f;f.view->set_guide_visible(false);f.press();f.move();
        if(reason==0)key(f.view.get(),Qt::Key_Escape);
        if(reason==1)f.view->set_measure_visible(false);
        if(reason==2)f.view->set_guide_visible(false);
        if(reason==3)f.view->set_zoom(2);
        if(reason==4){QEvent lost(QEvent::UngrabMouse);QApplication::sendEvent(f.view.get(),&lost);}
        if(reason==5){QEvent focus(QEvent::FocusOut);QApplication::sendEvent(f.view.get(),&focus);}
        if(reason==6){f.view->resize(230,190);drain();}
        if(reason==7)f.view.reset();
        check(f.owner->guide.records.empty()&&!f.owner->modified()&&!f.owner->can_undo()&&(!f.view||f.view->document_handoff_ready()),"safe cancellation removes only the temporary record without publishing history");
        check(f.owner->guide.enabled,"safe cancellation preserves reveal rather than restoring unrelated shared gate state");
    }
    Fixture edited;edited.press();edited.move();auto before=edited.owner->data;
    const auto red=retas::Pixel::rgba8(200,20,30);edited.owner->data.active_plane()->raster->set_pixel(10,10,red);edited.owner->commit(before,"new pixels");
    edited.view->cancel_gesture();
    check(edited.owner->guide.records.empty()&&edited.owner->data.active_plane()->raster->pixel(10,10)==red&&edited.owner->can_undo(),"typed rollback preserves a later unrelated pixel commit");
    Fixture newer;newer.press();newer.move();newer.owner->guide.records.back().position.value=99;newer.owner->commit_guide_created(0,"external guide");newer.view->cancel_gesture();
    check(newer.owner->guide.records.front().position.value==99&&newer.owner->can_undo(),"newer Guide generation prevents stale temporary-record deletion");
    Fixture rebound;rebound.press();rebound.move();auto replacement=std::make_shared<retas::Document>(retas::make_document(200,160));
    rebound.view->document=replacement;check(rebound.view->gesture_document()==rebound.owner,"rebound view still reports the old Guide owner during handoff");rebound.view->cancel_gesture();
    check(rebound.owner->guide.records.empty()&&replacement->guide.records.empty(),"rebind rollback edits the old owner only");
    Fixture deleted;QPointer<paintman::Canvas> weak(deleted.view.get());deleted.view->pixels_changed=[&](QRect){deleted.view.reset();};deleted.press();deleted.move();
    check(!weak&&deleted.owner->guide.records.empty()&&!deleted.owner->can_undo(),"synchronous preview destruction rolls back without using the deleted Canvas");
    Fixture completed;completed.view->changed=[&]{if(completed.owner->can_undo())completed.view.reset();};completed.press();completed.move();completed.release();
    check(!completed.view&&completed.owner->guide.records.size()==1&&completed.owner->can_undo(),"synchronous commit destruction retains committed Guide history");
    for(bool rebind:{false,true}){
        Fixture callback;auto replacement=std::make_shared<retas::Document>(retas::make_document(200,160));int stale_changed=0;
        callback.view->changed=[&]{if(callback.view->document==replacement)++stale_changed;};
        callback.view->pixels_changed=[&](QRect){
            callback.view->pixels_changed={};
            if(rebind)callback.view->document=replacement;
            else {auto before=callback.owner->data;callback.owner->data.active_plane()->raster->set_pixel(10,10,red);callback.owner->commit(before,"callback edit");}
        };
        callback.press();callback.move();
        check(callback.owner->guide.records.empty()&&callback.view->document_handoff_ready()&&!stale_changed,"preview callback rebind or edit immediately settles the old owner without stale changed notification");
        check(rebind?replacement->guide.records.empty():callback.owner->data.active_plane()->raster->pixel(10,10)==red,"callback-created document state survives typed immediate cleanup");
    }
    for(bool changed_callback:{false,true})for(const auto* tool:{"HAND","ZOOM","SPUI"})for(bool throwing:{false,true}){
        Fixture callback;
        const auto start_next=[&]{
            callback.view->pixels_changed={};callback.view->changed={};callback.view->cancel_gesture();callback.view->tool=tool;
            mouse(callback.view.get(),QEvent::MouseButtonPress,{80,80});
            if(throwing)throw std::runtime_error("callback failed after starting the next view session");
        };
        if(changed_callback)callback.view->changed=start_next;
        else callback.view->pixels_changed=[&](QRect){start_next();};
        callback.press();callback.move();
        check(callback.owner->guide.records.empty()&&!callback.owner->can_undo()&&!callback.view->document_handoff_ready(),"callback cancellation followed by a new HAND/ZOOM/SPUI session is not cancelled by the former Guide owner");
        callback.move({100,90});callback.release({100,90});
        check(callback.view->document_handoff_ready()&&callback.errors.empty(),"new view session survives a returning or throwing callback and releases normally");
        if(std::string_view(tool)=="HAND")check(callback.view->pan()==QPointF{},"callback-created HAND retains native fitting-page clamp");
        if(std::string_view(tool)=="ZOOM")check(callback.view->zoom()==2,"callback-created ZOOM still zooms on release");
    }
    Fixture shared;paintman::Canvas sibling(shared.owner);sibling.resize(222,182);sibling.set_view_transform(1,{});shared.press();shared.move();
    mouse(&sibling,QEvent::MouseButtonPress,{80,80});mouse(&sibling,QEvent::MouseButtonRelease,{80,80});
    check(shared.view->document_handoff_ready()&&shared.owner->guide.records.empty()&&shared.owner->can_undo(),"another view settles the temporary Guide before taking an artwork baseline");
}
void geometry(){
    Fixture f;check(f.view->drawable_rect()==QRect(22,22,200,160)&&f.view->document_to_viewport().map(QPointF(0,0))==QPointF(22,22),"measure reserves top and left 22px without shifting document input");
    f.view->set_view_transform(2,{});const auto focus=f.view->map_to_document(f.view->drawable_center());
    f.view->set_measure_visible(false);check(close(f.view->map_to_document(f.view->drawable_center()),focus),"Measure off keeps native document focus centered in the enlarged drawable");
    f.view->set_measure_visible(true);check(close(f.view->map_to_document(f.view->drawable_center()),focus)&&!f.owner->can_undo()&&!f.owner->modified(),"Measure on restores focused native geometry without content history");
    for(QPointF pan:{QPointF{},QPointF(.25,-.5)})for(double zoom:{1.0,1.5,2.0}){
        f.view->set_view_transform(zoom,pan);const auto point=QPointF(30.25,50.75);
        check(close(f.view->map_to_document(f.view->document_to_viewport().map(point)),point),"drawable transform round trips at fractional zoom/pan");
    }
    f.view->set_view_transform(1,{});f.view->tool="ZOOM";const QPointF anchor(80,90);const auto original=f.view->map_to_document(anchor);
    f.press(anchor);f.release(anchor);check(close(f.view->map_to_document(f.view->drawable_center()),{58,68})&&f.view->zoom()==2,"pointer zoom recenters the native integer focus with Measure enabled");
    f.view->set_view_transform(1,{});f.view->set_zoom_options({true,true,false});f.press({42,42});f.move({142,122});f.release({142,122});
    check(f.view->zoom()==2&&close(f.view->map_to_document(f.view->drawable_center()),{70,60}),"drag zoom fits drawable dimensions and centers the selected document area");
    f.view->set_view_transform(1,{});f.view->tool="LYMV";f.owner->data.layers[0].common.flags[2]=1;
    const auto red=retas::Pixel::rgba8(200,20,30);f.owner->data.active_plane()->raster->set_pixel(20,20,red);f.view->refresh();
    f.press({50,50});f.move({60,65});f.release({60,65});check(f.owner->data.composite_pixel(30,35)==red&&!f.owner->data.composite_pixel(20,20).a,"LYMV subtracts drawable origin before native mapping");
    auto replacement=std::make_shared<retas::Document>(retas::make_document(200,160));const auto center=f.view->map_to_document(f.view->drawable_center());
    auto prepared=f.view->prepare_document_view(replacement,center);f.view->commit_document_view(std::move(prepared));
    check(f.view->measure_visible()&&close(f.view->map_to_document(f.view->drawable_center()),center),"prepared document exchange retains Measure and drawable document center");
    f.view->setMinimumSize(0,0);f.view->resize(17,13);drain();f.view->fit();
    check(f.view->drawable_rect()==QRect(17,13,0,0)&&std::isfinite(f.view->zoom())&&f.view->zoom()>0,"smaller-than-ruler viewport has bounded nonnegative geometry");
}
void rendering_and_menu(){
    Fixture f;f.owner->guide.records={{{58,0,144},1,0}};QImage first(f.view->size(),QImage::Format_ARGB32);f.view->render(&first);
    check(first.pixelColor(80,100)!=Qt::white&&first.pixelColor(80,10)==Qt::white,"Guide spans drawable but cannot paint across the ruler band");
    check(first.pixelColor(28,20)==Qt::black&&first.pixelColor(20,28)==Qt::black,"1mm ticks land six pixels from the drawable zero on both strips");
    f.owner->grid.enabled=false;f.view->grid_visible=false;f.owner->grid.position[0]={10,0,144};QImage moved(f.view->size(),QImage::Format_ARGB32);f.view->render(&moved);
    check(first.copy(22,0,200,22)!=moved.copy(22,0,200,22),"hidden and disabled Grid typed origin still updates ruler zero");
    f.owner->data.base.dialog_dpi=288;QImage dpi(f.view->size(),QImage::Format_ARGB32);f.view->render(&dpi);
    check(dpi.copy(22,0,200,22)!=moved.copy(22,0,200,22),"ruler responds to dialog DPI independently of actual page DPI");
    f.view->set_view_transform(1,{0,200001});QImage far(f.view->size(),QImage::Format_ARGB32);f.view->render(&far);
    check(far.pixelColor(80,100)!=far.pixelColor(81,100),"Guide still spans drawable when orthogonal pan exceeds a fixed document endpoint");
    paintman::MainWindow window;auto* action=window.findChild<QAction*>("VIEW_MEASURE");
    check(action&&action->isCheckable()&&!action->isChecked(),"VIEW_MEASURE is available as a checkable per-view command, default off");
    QTemporaryDir files;const auto path=files.filePath("ruler.cel");retas::Document file(retas::make_document(200,160));file.save(paintman::native_path(path));
    window.open_file(path);action->trigger();
    check(window.active_canvas()->measure_visible()&&action->isChecked(),"menu command toggles Measure on the active canvas");
    action->trigger();check(!window.active_canvas()->measure_visible()&&!action->isChecked(),"menu command toggles Measure off without editing document content");
}
}
int main(int argc,char** argv){QApplication app(argc,argv);QStandardPaths::setTestModeEnabled(true);QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());
    QCoreApplication::setOrganizationName("PaintManGuideContracts");QCoreApplication::setApplicationName("Guide");
    try{creation();release_and_gate();cancellation();geometry();rendering_and_menu();std::cout<<"PASS "<<checks<<" Guide UI contracts\n";return 0;}
    catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}}
