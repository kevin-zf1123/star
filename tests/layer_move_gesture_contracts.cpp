#include "retas/raster_stroke_session.hpp"
#include "main_window.hpp"
#include "options/layer_move_options.hpp"
#include "platform_paths.hpp"
#include "retas/vector_geometry.hpp"
#include <QAction>
#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QRadioButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QToolButton>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
const auto red=retas::Pixel::rgba8(220,20,30);
void mouse(paintman::Canvas* canvas,QEvent::Type type,QPointF point,Qt::KeyboardModifiers modifiers=Qt::NoModifier,Qt::MouseButton button=Qt::LeftButton){
    QMouseEvent event(type,point,canvas->mapToGlobal(point.toPoint()),type==QEvent::MouseMove?Qt::NoButton:button,
        type==QEvent::MouseButtonRelease?Qt::NoButton:button,modifiers);
    QApplication::sendEvent(canvas,&event);
}
void key(QWidget* widget,QEvent::Type type,int code,Qt::KeyboardModifiers modifiers=Qt::NoModifier,bool repeat=false,QString text={}){
    QKeyEvent event(type,code,modifiers,text,repeat);QApplication::sendEvent(widget,&event);
}
struct Fixture {
    std::shared_ptr<retas::Document> owner;
    std::unique_ptr<paintman::Canvas> canvas;
    std::vector<QString> errors;
    QPointF latest{30,30};Qt::KeyboardModifiers latest_modifiers{Qt::NoModifier};
    Fixture(double zoom=1,QPointF pan={}):owner(std::make_shared<retas::Document>(retas::make_document(200,160))){
        owner->data.layers[0].common.flags[2]=1;owner->data.active_plane()->raster->set_pixel(20,20,red);
        canvas=std::make_unique<paintman::Canvas>(owner);canvas->tool="LYMV";canvas->resize(int(200*zoom),int(160*zoom));
        canvas->set_view_transform(zoom,pan);canvas->error=[this](QString error){errors.push_back(error);};canvas->show();drain();
    }
    void press(QPointF p={30,30}){latest=p;latest_modifiers=Qt::NoModifier;mouse(canvas.get(),QEvent::MouseButtonPress,p);}
    void move(QPointF p,Qt::KeyboardModifiers modifiers=Qt::NoModifier){latest=p;latest_modifiers=modifiers;mouse(canvas.get(),QEvent::MouseMove,p,modifiers);}
    void release(QPointF p){latest=p;mouse(canvas.get(),QEvent::MouseButtonRelease,p,latest_modifiers);}
    void release(){release(latest);}
    void down(int code,Qt::KeyboardModifiers modifiers=Qt::NoModifier,bool repeat=false){key(canvas.get(),QEvent::KeyPress,code,modifiers,repeat);}
    void up(int code,Qt::KeyboardModifiers modifiers=Qt::NoModifier,bool repeat=false){key(canvas.get(),QEvent::KeyRelease,code,modifiers,repeat);}
};
void pointer(){
    Fixture f;auto& data=f.owner->data;
    data.layers.push_back(data.layers[0]);data.layers[1].common.flags[1]=0;
    data.layers.push_back(data.layers[0]);data.layers[2].common.flags[0]=1;data.layers[2].planes[0].raster->tiles.clear();
    const auto before=data.composite();f.canvas->refresh();f.press();
    check(!f.canvas->document_handoff_ready()&&!f.owner->can_undo(),"pointer begin owns a rollback snapshot before any history is published");
    f.move({40,35});
    check(data.composite_pixel(30,25)==red&&!data.composite_pixel(20,20).a&&!f.owner->modified(),"pointer increment moves raster content live before releasing history");
    check(data.layers[1].common.x==0&&data.layers[2].common.x==0,"selected hidden and inhibited participants remain stationary");
    f.release({150,120});const auto moved=data.composite();
    check(f.canvas->document_handoff_ready()&&f.owner->can_undo()&&f.owner->modified()&&data.composite_pixel(140,110)==red&&!data.composite_pixel(30,25).a,
          "the shared pointer pump accepts the final release sample before committing the move group once");
    f.owner->undo();check(data.composite().same_pixels(before)&&!f.owner->can_undo()&&!f.owner->modified(),"one Undo restores every pre-move descriptor and original pixels");
    f.owner->redo();check(data.composite().same_pixels(moved)&&f.errors.empty(),"Redo restores the complete moved group without input errors");
    Fixture click;click.press({0.1,0.1});click.move({0.9,0.9});click.release();
    check(!click.owner->can_undo()&&!click.owner->modified()&&click.canvas->document_handoff_ready(),"same-truncated press, move and release add no history");
    Fixture off;off.owner->set_history_limit(0);off.press();off.release({40,35});
    check(off.owner->data.composite_pixel(30,25)==red&&!off.owner->can_undo()&&off.owner->modified()
          &&off.canvas->document_handoff_ready(),"moving a layer publishes content with undo disabled");
    Fixture endpoint;endpoint.press();endpoint.release({40,35});
    check(endpoint.owner->data.composite_pixel(30,25)==red&&endpoint.owner->can_undo(),"release-only pointer displacement is accepted even without a delivered intermediate move");
}
void actual_attached_lifecycle(){
    Fixture f;f.canvas->tool="BRSH";f.canvas->brush_tool_settings.sampling_on=1;f.canvas->brush_tool_settings.sampling_level=4;f.canvas->brush_tool_settings.width_px=4;
    f.press({20,70});f.move({80,70});const auto active=f.owner->attached_temporary_layers();
    check(active&&active->vector&&active->raster&&!retas::decode_vector_line_archive(*active->vector).models.empty()&&!active->raster->planes[0].raster->tiles.empty()&&!f.owner->can_undo(),"actual Canvas sampled Brush publishes nonempty runtime RV and coverage carriers before artwork history");
    f.canvas->cancel_gesture();const auto empty=f.owner->attached_temporary_layers();
    check(empty&&empty->vector&&empty->raster&&retas::decode_vector_line_archive(*empty->vector).models.empty()&&empty->raster->planes[0].raster->tiles.empty()&&!f.owner->can_undo(),"Brush cancellation flushes pools and blocks while retaining native carrier objects and geometry");
    f.canvas->tool="LYMV";f.press();f.move({40,35});
    check(f.owner->attached_temporary_layers()->vector->common.width==456&&f.owner->attached_temporary_layers()->raster->common.width==456,"LYMV pointer moves the persistent empty factory carriers with the current root");
    f.canvas->cancel_gesture();check(f.owner->attached_temporary_layers()==empty&&f.owner->data.layers[0].common.width==200&&!f.owner->can_undo(),"LYMV Escape restores persistent pair and primary geometry as one rollback");
    f.press();f.move({40,35});const auto moved=f.owner->attached_temporary_layers();f.release();f.owner->undo();
    check(f.owner->attached_temporary_layers()==empty&&f.owner->data.layers[0].common.width==200,"public pointer Undo restores its captured factory pair");f.owner->redo();
    check(f.owner->attached_temporary_layers()==moved&&f.owner->data.layers[0].common.width==456,"public pointer Redo restores the exact moved pair");f.owner->undo();
    f.press();f.move({40,35});f.canvas.reset();check(f.owner->attached_temporary_layers()==empty&&f.owner->data.layers[0].common.width==200&&!f.owner->can_undo(),"closing a Canvas with unfinished LYMV restores primary and attached pair together");
    Fixture independent;independent.canvas->tool="BRSH";
    independent.owner->publish_attached_temporary_layers(std::make_shared<retas::AttachedTemporaryLayers>(retas::make_attached_temporary_layers(64,64,144,8)));
    independent.press({20,70});independent.move({80,70});const auto bound=independent.owner->attached_temporary_layers();
    check(bound->vector->common.width==64&&bound->vector->common.height==64&&bound->vector->common.depth==8&&bound->vector->planes.back().raster->width==512&&bound->raster->common.width==200&&bound->raster->common.height==160,"ordinary Brush binding preserves bootstrap vector geometry/depth while expanding only the coverage carrier");
    check(bound->raster->common.flags[1]==1,"ordinary raster binding activates Doc290 independently of its current pixel count");
    independent.canvas->cancel_gesture();check(independent.owner->attached_temporary_layers()->raster->planes[0].raster->tiles.empty(),"cancelling a direct first-dab Brush flushes coverage instead of retaining the initial dab");
    Fixture stale;stale.canvas->tool="BRSH";stale.press({20,70});const auto foreign=std::make_shared<retas::AttachedTemporaryLayers>(retas::make_attached_temporary_layers(77,66,144));stale.owner->publish_attached_temporary_layers(foreign);stale.canvas->cancel_gesture();
    check(stale.owner->attached_temporary_layers()==foreign,"stale producer cancellation preserves a newer carrier publication");
    Fixture closed;closed.canvas->tool="BRSH";closed.canvas->brush_tool_settings.sampling_on=1;closed.press({20,70});closed.move({80,70});closed.canvas.reset();
    const auto clean=closed.owner->attached_temporary_layers();check(clean&&clean->vector&&retas::decode_vector_line_archive(*clean->vector).models.empty()&&clean->raster->planes[0].raster->tiles.empty()&&!closed.owner->can_undo(),"Canvas destruction flushes only its owned producer and retains empty native objects");
}
void phase_and_keyboard(){
    Fixture f(2);const auto before=f.owner->data.composite();f.press({0,0});f.move({1,0});f.release();
    check(f.owner->modified()&&f.owner->state_generation()==1&&f.owner->data.composite().same_pixels(before),
          "a changed raw point at 200 percent commits even when mapped document displacement is zero");
    f.down(Qt::Key_Right);check(f.owner->data.composite_pixel(21,20)==red&&f.owner->state_generation()==1,"keyboard begins from the raw phase retained by the pointer session");
    f.up(Qt::Key_Shift);check(!f.canvas->document_handoff_ready()&&f.owner->state_generation()==1,"Shift key-up does not end an arrow group");
    f.up(Qt::Key_Right,Qt::NoModifier,true);check(!f.canvas->document_handoff_ready(),"synthetic auto-repeat key-up does not split a held arrow group");
    f.down(Qt::Key_Right,Qt::NoModifier,true);f.up(Qt::Key_Up);
    check(f.canvas->document_handoff_ready()&&f.owner->state_generation()==2&&f.canvas->layer_move_phase->point==retas::ViewPoint{3,0},
          "the first real key-up of any arrow commits all repeated nudges and retains phase");
    f.down(Qt::Key_Right,Qt::NoModifier,true);f.up(Qt::Key_Right);
    check(f.owner->state_generation()==3&&f.owner->data.composite_pixel(22,20)==red,"a still-held arrow repeat starts a new group after another arrow key-up");
    f.canvas->tool="BRSH";f.canvas->tool="LYMV";f.down(Qt::Key_Right,Qt::ShiftModifier);f.up(Qt::Key_Right,Qt::ShiftModifier);
    check(f.owner->state_generation()==4&&f.owner->data.composite_pixel(27,20)==red,"Shift arrow adds ten view pixels and tool switches retain phase");
    int count=0;while(f.owner->can_undo()){f.owner->undo();++count;}
    check(count==4&&f.owner->data.composite().same_pixels(before)&&!f.owner->modified(),"keyboard groups and zero-displacement pointer history undo at their actual release boundaries");
    Fixture native(2);native.press({524288,0});native.move({524289,0});native.release();
    check(native.owner->data.composite_pixel(21,20)==red,"representable Canvas path actually executes the native fixed-point wrap mapper");
    Fixture fractional(2,{0.25,-0.5});fractional.press({10.9,10.9});fractional.move({11.1,11.1});fractional.release();
    check(fractional.owner->data.composite_pixel(20,21)==red&&fractional.canvas->pan()==QPointF(0.25,-0.5),
          "fractional projection extension maps each truncated point with its frozen inverse and preserves pan");
}
void constrain(){
    Fixture f(2);f.press({0,0});f.move({1,0},Qt::ShiftModifier);f.move({1,8},Qt::ShiftModifier);
    check(f.owner->data.composite_pixel(20,20)==red,"first zero/zero mapped delta latches horizontal on a Shift tie");
    f.move({2,10});check(f.owner->data.composite_pixel(21,21)==red,"releasing Shift clears the axis latch and applies the next incremental delta");
    f.move({2,14},Qt::ShiftModifier);f.move({8,14},Qt::ShiftModifier);f.release();
    check(f.owner->data.composite_pixel(21,23)==red&&f.owner->state_generation()==1,"a later Shift constraint relatches vertically and preserves raw phase while blocking X");
}
void cancellation(){
    for(int kind=0;kind<7;++kind){
        Fixture f;f.owner->transact("redo sentinel",[](auto& data){data.active_plane()->raster->set_pixel(2,2,red);});f.owner->undo();
        const auto generation=f.owner->state_generation();const auto original=f.owner->data.composite();
        f.press();f.move({40,35});
        if(kind==0)f.canvas->set_zoom(2);
        if(kind==1)f.canvas->set_view_transform(1,{0.25,-0.5});
        if(kind==2){f.canvas->resize(301,201);drain();}
        if(kind>=3&&kind<6){QEvent event(kind==3?QEvent::UngrabMouse:kind==4?QEvent::WindowDeactivate:QEvent::FocusOut);QApplication::sendEvent(f.canvas.get(),&event);}
        if(kind==6)f.canvas->fit();
        f.release();
        check(f.canvas->document_handoff_ready()&&f.owner->data.composite().same_pixels(original)&&f.owner->state_generation()==generation
              &&!f.owner->can_undo()&&f.owner->can_redo()&&!f.owner->modified(),"view changes or lost input ownership roll back the complete live move without losing redo");
    }
    Fixture hidden;hidden.canvas->set_layer_move_settings({retas::LayerMoveTarget::Guide});hidden.canvas->set_guide_visible(false);hidden.press();
    check(hidden.canvas->document_handoff_ready()&&!hidden.owner->can_undo()&&hidden.errors.empty()
          &&hidden.canvas->layer_move_phase->revision==0,"hidden Guide rejects before capture, phase mutation or history");
    Fixture empty;empty.owner->data.layers[0].common.flags[2]=0;empty.press();empty.release();
    check(empty.canvas->document_handoff_ready()&&!empty.owner->can_undo()&&empty.canvas->layer_move_phase->revision==0,"empty selection cannot fall back to the current layer");
    Fixture overflow;overflow.owner->data.layers[0].common.x=std::numeric_limits<int>::max()-200;
    const auto original=retas::encode_cel(overflow.owner->data);overflow.press();overflow.move({31,30});overflow.release();
    check(overflow.errors.size()==1&&overflow.canvas->document_handoff_ready()&&!overflow.owner->can_undo()
          &&retas::encode_cel(overflow.owner->data)==original,"invalid live geometry restores the captured group and leaves no history");
}
void grid_target(){
    Fixture f;f.canvas->set_layer_move_settings({retas::LayerMoveTarget::Grid});f.press();f.release();
    check(f.canvas->document_handoff_ready()&&f.canvas->layer_move_phase->revision==0&&f.errors.empty(),"hidden Grid rejects before capturing history or advancing phase");
    f.canvas->set_grid_visible(true);const auto encoded=retas::encode_cel(f.owner->data);const auto image=f.canvas->grab().toImage();
    const auto rendered=f.canvas->rendered_pixels;
    f.press();f.move({33,35});
    check(f.owner->grid.origin==std::array<int,2>{3,5}&&!f.owner->can_undo()&&!f.owner->modified(),"Grid pointer updates only live auxiliary origin before commit");
    f.release();
    check(f.owner->can_undo()&&!f.owner->modified()&&f.owner->state_generation()==1
          &&retas::encode_cel(f.owner->data)==encoded&&f.canvas->rendered_pixels==rendered,"Grid commit has non-dirty history and does not rerender or change document pixels");
    check(f.canvas->grab().toImage()!=image,"Grid overlay drawing follows the moved origin");
    f.owner->grid.spacing.value=20;f.owner->grid.subdivisions=2;f.canvas->set_grid_visible(false);
    f.owner->undo();check(f.owner->grid.origin==std::array<int,2>{}&&f.owner->grid.spacing.value==20
          &&f.owner->grid.subdivisions==2&&!f.canvas->grid_visible&&f.owner->grid.enabled&&!f.owner->modified(),"Grid undo leaves spacing, subdivisions and per-view visibility untouched");
    f.owner->redo();check(f.owner->grid.origin==std::array<int,2>{3,5}&&!f.owner->modified(),"Grid redo is available even while hidden and keeps file clean");
    f.canvas->set_grid_visible(true);f.press();f.move({34,30});f.canvas->set_grid_visible(false);
    check(f.canvas->document_handoff_ready()&&f.owner->grid.origin==std::array<int,2>{3,5}&&!f.canvas->grid_visible,
          "hiding Grid during drag rolls back the gesture without restoring the old view flag");
    f.canvas->set_grid_visible(true);f.press();f.move({34,30});f.owner->data.current_layer=-1;f.canvas->cancel_gesture();
    check(f.owner->data.current_layer==-1&&f.owner->grid.origin==std::array<int,2>{3,5},"Grid rollback preserves later root selection rather than restoring a whole document snapshot");
    f.owner->data.current_layer=0;f.owner->data.unrestored_external_content=true;
    f.down(Qt::Key_Right,Qt::ShiftModifier);f.up(Qt::Key_Right);
    check(f.owner->grid.origin==std::array<int,2>{13,5}&&!f.owner->modified()&&f.errors.empty(),"Grid can be nudged over unsupported artwork without editing that artwork");
    Fixture phase(2);phase.canvas->set_layer_move_settings({retas::LayerMoveTarget::Grid});phase.canvas->set_grid_visible(true);
    phase.press({0,0});phase.move({1,0});phase.release();
    check(phase.owner->grid.origin==std::array<int,2>{}&&phase.owner->can_undo()&&!phase.owner->modified(),"zero mapped Grid phase still commits a clean history entry");
    phase.down(Qt::Key_Right);phase.up(Qt::Key_Right);
    check(phase.owner->grid.origin==std::array<int,2>{1,0}&&phase.owner->state_generation()==2,"Grid arrow group retains the pointer raw phase");
    Fixture destroyed;destroyed.canvas->set_layer_move_settings({retas::LayerMoveTarget::Grid});destroyed.canvas->set_grid_visible(true);
    destroyed.press();destroyed.canvas->pixels_changed=[&](QRect){destroyed.canvas.reset();};destroyed.move({40,35});
    check(!destroyed.canvas&&destroyed.owner->grid.origin==std::array<int,2>{}&&!destroyed.owner->can_undo(),"Grid destruction from a live notification restores its origin snapshot");
}
void guide_target(){
    Fixture f;f.canvas->set_layer_move_settings({retas::LayerMoveTarget::Guide});
    f.owner->guide.records={{{40,0,144},1,7},{{12,2,72},0,-3}};
    const auto before=f.owner->guide;const auto grid=f.owner->grid;const auto encoded=retas::encode_cel(f.owner->data);
    const auto image=f.canvas->grab().toImage();const auto rendered=f.canvas->rendered_pixels;
    f.press();f.move({33,35});auto expected=before;retas::move_guide(expected,3,5);
    check(f.owner->guide==expected&&!f.owner->can_undo()&&!f.owner->modified(),"Guide drag moves both record axes and cached point live while retaining full record metadata");
    f.release();
    check(f.owner->guide==expected&&f.owner->grid==grid&&retas::encode_cel(f.owner->data)==encoded
        &&f.canvas->rendered_pixels==rendered&&f.owner->can_undo()&&!f.owner->modified(),"Guide release at the last sample commits one overlay-only clean history item");
    check(f.canvas->grab().toImage()!=image,"Guide overlay follows translated record coordinates");
    f.owner->guide.position[0]={7,1,72};f.owner->guide.records[0].marker=13;f.owner->guide.enabled=false;
    f.owner->undo();
    check(f.owner->guide.origin==std::array<int,2>{}&&f.owner->guide.position[0]==retas::Length{7,1,72}
        &&f.owner->guide.records[0].marker==13&&!f.owner->guide.enabled&&!f.owner->modified(),"Guide move Undo replays only delta and preserves current marker, typed common origin and disabled support gate");
    f.owner->redo();check(f.owner->guide.origin==std::array<int,2>{3,5}&&!f.owner->modified(),"Guide movement Redo works while hidden without ordinary dirty");
    f.press();check(f.canvas->document_handoff_ready(),"disabled shared Guide gate prevents admission even when view visibility remains true");
    f.canvas->set_guide_visible(true);f.press();f.move({38,34});f.owner->guide.records[0].marker=21;
    f.owner->guide.position[1]={8,1,100};f.owner->data.current_layer=-1;f.canvas->set_guide_visible(false);
    check(f.canvas->document_handoff_ready()&&f.owner->guide.origin==std::array<int,2>{3,5}
        &&f.owner->guide.records[0].marker==21&&f.owner->guide.position[1]==retas::Length{8,1,100}
        &&f.owner->data.current_layer==-1&&!f.canvas->guide_visible,"Guide cancellation restores only moved fields without overwriting later markers, common origins, root selection or visibility");
    Fixture empty;empty.canvas->set_layer_move_settings({retas::LayerMoveTarget::Guide});empty.press();empty.move({33,35});empty.release();
    check(empty.owner->guide.records.empty()&&empty.owner->guide.origin==std::array<int,2>{3,5}&&empty.owner->can_undo()
        &&!empty.owner->modified()&&empty.errors.empty(),"empty Guide support still admits movement and cached-point history");
    Fixture phase(2);phase.canvas->set_layer_move_settings({retas::LayerMoveTarget::Guide});phase.press({0,0});phase.move({1,0});phase.release();
    check(phase.owner->guide.origin==std::array<int,2>{}&&phase.owner->can_undo()&&!phase.owner->modified(),"zero document displacement retains a changed Guide raw phase and history boundary");
    phase.down(Qt::Key_Right);phase.up(Qt::Key_Right);check(phase.owner->guide.origin==std::array<int,2>{1,0},"Guide arrow movement resumes the pointer phase");
    Fixture destroyed;destroyed.canvas->set_layer_move_settings({retas::LayerMoveTarget::Guide});destroyed.owner->guide=before;
    destroyed.press();destroyed.canvas->pixels_changed=[&](QRect){destroyed.canvas.reset();};destroyed.move({40,35});
    check(!destroyed.canvas&&destroyed.owner->guide==before&&!destroyed.owner->can_undo(),"Guide destruction during preview restores record lengths and cached origin");
    Fixture margins;margins.canvas->resize(320,240);margins.canvas->set_view_transform(1,{});drain();
    const auto plain=margins.canvas->grab().toImage();margins.owner->guide.records={{{40,0,144},1,0}};
    const auto overlay=margins.canvas->grab().toImage();const int x=int(margins.canvas->document_to_viewport().map(QPointF(40,0)).x());
    const auto scale=overlay.devicePixelRatio();
    check(overlay.pixel(int(x*scale),int(2*scale))!=plain.pixel(int(x*scale),int(2*scale)),"Guide spans the drawable client outside the page bounds");
    Fixture content;content.canvas->set_layer_move_settings({retas::LayerMoveTarget::Guide});content.owner->guide=before;
    content.press();content.canvas->pixels_changed=[&](QRect){content.canvas->pixels_changed={};content.owner->transact("new pixels",[](auto& data){data.active_plane()->raster->set_pixel(3,3,red);});};
    content.move({33,35});content.release();
    check(content.owner->guide==before&&content.owner->modified()&&content.owner->data.composite_pixel(3,3)==red
        &&content.owner->guide_generation()==0,"unrelated content commit invalidates the gesture but rolls back its still-owned Guide preview without losing new artwork");
    content.owner->undo();check(!content.owner->can_undo()&&content.owner->guide==before,"aborted Guide preview leaves only the callback's legitimate artwork history");
    Fixture rebound;rebound.canvas->set_layer_move_settings({retas::LayerMoveTarget::Guide});rebound.owner->guide=before;
    paintman::Canvas peer(rebound.owner);peer.resize(200,160);peer.set_view_transform(1,{});peer.show();drain();
    rebound.canvas->activateWindow();rebound.canvas->setFocus();drain();
    struct Counter:QObject{int paints{};bool eventFilter(QObject*,QEvent* e) override{if(e->type()==QEvent::Paint)++paints;return false;}} counter;
    peer.installEventFilter(&counter);const auto replacement=std::make_shared<retas::Document>(retas::make_document(200,160));
    bool moved_peer=false;rebound.press();rebound.canvas->pixels_changed=[&](QRect){
        rebound.canvas->pixels_changed={};peer.update();drain();moved_peer=rebound.owner->guide.origin==std::array<int,2>{3,5};counter.paints=0;
        rebound.canvas->document=replacement;rebound.canvas->cancel_gesture();
    };rebound.move({33,35});drain();
    check(moved_peer&&counter.paints>0&&rebound.owner->guide==before&&rebound.canvas->document==replacement
        &&rebound.canvas->document_handoff_ready(),"Guide rollback refreshes its old-owner sibling even after the initiating Canvas was rebound");
}
void reentry(){
    for(bool throws:{false,true}){
        Fixture f;f.press();bool called=false;
        f.canvas->pixels_changed=[&](QRect){
            called=true;f.canvas->pixels_changed={};f.canvas->cancel_gesture();f.canvas->tool="BRSH";
            f.canvas->pressure_enabled=false;f.canvas->options.color=red;f.canvas->brush_tool_settings.width_px=3;
            mouse(f.canvas.get(),QEvent::MouseButtonPress,{60,60});
            if(throws)throw std::runtime_error("obsolete move notification");
        };
        f.move({40,35});
        check(called&&!f.canvas->document_handoff_ready()&&f.owner->data.composite_pixel(20,20)==red
              &&!f.owner->data.composite_pixel(60,60).a,"move callbacks can cancel the old move and begin a private brush session without the outer operation cancelling it");
        mouse(f.canvas.get(),QEvent::MouseMove,{65,60});check(qAlpha(f.canvas->display_cache().pixel(62,60))>0&&!f.owner->data.composite_pixel(62,60).a,"replacement brush paints only its private display cache until release");
        f.release({65,60});check(f.owner->can_undo()&&f.owner->state_generation()==1,"callback-created replacement gesture keeps its independent commit boundary");
    }
    Fixture deleted;const auto original=deleted.owner->data.composite();deleted.press();
    deleted.canvas->pixels_changed=[&](QRect){deleted.canvas.reset();};deleted.move({40,35});
    check(!deleted.canvas&&!deleted.owner->can_undo()&&deleted.owner->data.composite().same_pixels(original),"destroying the Canvas from live move notification restores its owned rollback snapshot");
    Fixture provider;provider.press();provider.move({40,35});
    provider.canvas->pixels_changed=[&](QRect){provider.canvas->pixels_changed={};provider.canvas->set_layer_move_settings({retas::LayerMoveTarget::Guide});};
    provider.canvas->set_layer_move_settings({retas::LayerMoveTarget::Grid});
    check(provider.canvas->layer_move_settings.target==retas::LayerMoveTarget::Guide&&provider.canvas->document_handoff_ready()
          &&provider.owner->data.composite_pixel(20,20)==red&&!provider.owner->can_undo(),"a nested provider change wins over the older mode that triggered rollback");
    for(int kind=0;kind<3;++kind){
        Fixture view;const auto transform=view.canvas->document_to_viewport();view.press();view.move({40,35});
        view.canvas->pixels_changed=[&](QRect){
            view.canvas->pixels_changed={};view.canvas->tool=kind==0?"HAND":kind==1?"ZOOM":"SPUI";
            mouse(view.canvas.get(),QEvent::MouseButtonPress,{70,60},Qt::NoModifier,kind==0?Qt::MiddleButton:Qt::LeftButton);
        };
        if(kind==0)view.canvas->set_zoom(2);
        if(kind==1)view.canvas->fit();
        if(kind==2)view.canvas->set_view_transform(2,{3.4,-4.6});
        check(view.canvas->document_to_viewport()==transform&&!view.canvas->document_handoff_ready()
              &&view.owner->data.composite_pixel(20,20)==red,"a rollback callback's new HAND, ZOOM or SPUI session blocks the older view change");
        if(kind==0){mouse(view.canvas.get(),QEvent::MouseMove,{80,65},Qt::NoModifier,Qt::MiddleButton);
            check(view.canvas->pan()==QPointF{}&&view.canvas->zoom()==1,"callback-created HAND continues from its original pan baseline without a zoom jump");}
        mouse(view.canvas.get(),QEvent::MouseButtonRelease,{70,60},Qt::NoModifier,kind==0?Qt::MiddleButton:Qt::LeftButton);
        check(view.canvas->document_handoff_ready()&&!view.owner->can_undo(),"callback-created view-only session finishes without a discarded move history");
    }
}
void oriented_move(){
    for(int degrees:{90,180})for(bool mirror:{false,true}){
        Fixture f;f.canvas->set_selection_view_orientation(degrees,mirror);f.press();f.move({40,35});f.release();
        const int dx=degrees==90?(mirror?-5:5):(mirror?10:-10),dy=degrees==90?-10:-5;
        check(f.owner->can_undo()&&f.owner->data.composite_pixel(20+dx,20+dy)==red,"LYMV actual pointer uses native transpose inverse for rotated and flipped views");f.owner->undo();check(f.owner->data.composite_pixel(20,20)==red&&!f.owner->can_undo(),"oriented layer movement undoes as one native geometry group");
    }
}
void quantized_move(){
    auto owner=std::make_shared<retas::Document>(retas::make_document(640,400));owner->data.layers[0].common.flags[2]=1;owner->data.active_plane()->raster->set_pixel(317,198,red);
    paintman::Canvas c(owner);c.resize(256,160);c.set_view_transform(684.0/4096,{});c.set_selection_view_orientation(45);c.tool="LYMV";
    mouse(&c,QEvent::MouseButtonPress,{128,80});mouse(&c,QEvent::MouseButtonRelease,{129,80});
    check(owner->can_undo()&&owner->data.composite_pixel(323,198)==red&&!owner->data.composite_pixel(317,198).a,"45-degree reduced LYMV maps raw integer phase through native quantized transpose rather than floating inverse");
}
void orientation_reentry(){
    Fixture f;f.press();f.move({40,35});bool called{};
    f.canvas->pixels_changed=[&](QRect){f.canvas->pixels_changed={};called=true;f.canvas->set_selection_view_orientation(180);};
    f.canvas->set_selection_view_orientation(90);
    check(called&&f.canvas->selection_view_orientation()==std::array<int,3>{180,0,0}&&f.canvas->document_handoff_ready()&&!f.owner->can_undo()&&f.owner->data.composite_pixel(20,20)==red,"recursive orientation change survives the older setter's Layer Move rollback notification");
}
void shared_views(){
    for(bool same_document:{true,false}){
        Fixture first;
        auto second=same_document?first.owner:std::make_shared<retas::Document>(first.owner->data);
        paintman::Canvas peer(second);peer.resize(200,160);peer.set_view_transform(1,{});peer.tool="LYMV";
        peer.layer_move_phase=first.canvas->layer_move_phase;
        first.press();first.move({40,35});
        mouse(&peer,QEvent::MouseButtonPress,{50,50});
        check(first.canvas->document_handoff_ready()&&!peer.document_handoff_ready()&&!first.owner->can_undo()
              &&first.owner->data.composite_pixel(20,20)==red,"another view settles the shared tool phase before taking its own move snapshot");
        mouse(&peer,QEvent::MouseMove,{51,50});mouse(&peer,QEvent::MouseButtonRelease,{51,50});
        check(peer.document_handoff_ready()&&second->data.composite_pixel(21,20)==red&&second->state_generation()==1,
              "the new view commits its own group after shared-phase settlement");
    }
    Fixture original;
    paintman::Canvas contender(original.owner);contender.resize(200,160);contender.set_view_transform(1,{});contender.tool="LYMV";
    contender.layer_move_phase=original.canvas->layer_move_phase;
    original.press();original.move({40,35});bool nested=false;
    original.canvas->pixels_changed=[&](QRect){
        original.canvas->pixels_changed={};nested=true;original.press({60,60});
    };
    mouse(&contender,QEvent::MouseButtonPress,{50,50});
    check(nested&&contender.document_handoff_ready()&&!original.canvas->document_handoff_ready(),
          "a settlement callback-created move wins instead of receiving an overlapping baseline");
    original.move({61,60});original.release();
    check(original.owner->state_generation()==1&&original.owner->data.composite_pixel(21,20)==red,"the winning callback-created view can finish its independent move");
    Fixture source;
    paintman::Canvas outer(source.owner);outer.resize(200,160);outer.set_view_transform(1,{});outer.tool="LYMV";
    outer.layer_move_phase=source.canvas->layer_move_phase;
    std::unique_ptr<paintman::Canvas> created;
    source.press();source.move({40,35});
    source.canvas->pixels_changed=[&](QRect){
        source.canvas->pixels_changed={};created=std::make_unique<paintman::Canvas>(source.owner);
        created->resize(200,160);created->set_view_transform(1,{});created->tool="BRSH";
        created->pressure_enabled=false;created->brush_tool_settings.width_px=3;created->options.color=red;
        mouse(created.get(),QEvent::MouseButtonPress,{60,60});
    };
    mouse(&outer,QEvent::MouseButtonPress,{50,50});
    check(created&&outer.document_handoff_ready()&&!created->document_handoff_ready(),
          "a newly created third view during settlement prevents an overlapping outer baseline");
    mouse(created.get(),QEvent::MouseMove,{65,60});mouse(created.get(),QEvent::MouseButtonRelease,{65,60});
    check(source.owner->state_generation()==1&&source.owner->data.composite_pixel(62,60)==red,
          "the third view retains its live pixels and independent history after the outer begin is rejected");
    Fixture hand_source;
    paintman::Canvas hand_outer(hand_source.owner);hand_outer.resize(200,160);hand_outer.set_view_transform(1,{});hand_outer.tool="LYMV";
    hand_outer.layer_move_phase=hand_source.canvas->layer_move_phase;
    hand_source.press();hand_source.move({40,35});const auto phase_revision=hand_outer.layer_move_phase->revision;
    hand_source.canvas->pixels_changed=[&](QRect){
        hand_source.canvas->pixels_changed={};
        mouse(&hand_outer,QEvent::MouseButtonPress,{70,60},Qt::NoModifier,Qt::MiddleButton);
    };
    mouse(&hand_outer,QEvent::MouseButtonPress,{50,50});
    check(hand_outer.layer_move_phase->revision==phase_revision&&!hand_outer.document_handoff_ready(),
          "a callback-created middle pan on the entering Canvas prevents LYMV from claiming its phase or baseline");
    mouse(&hand_outer,QEvent::MouseMove,{80,65},Qt::NoModifier,Qt::MiddleButton);
    mouse(&hand_outer,QEvent::MouseButtonRelease,{80,65},Qt::NoModifier,Qt::MiddleButton);
    check(hand_outer.document_handoff_ready()&&hand_outer.pan()==QPointF{}&&!hand_source.owner->can_undo()
          &&hand_source.owner->data.composite_pixel(20,20)==red,"the callback-created middle pan ends cleanly with no hidden LYMV session");
}
QAction* action(paintman::MainWindow& window,const char* id){
    auto* result=window.findChild<QAction*>(id);check(result,"public action exists");return result;
}
void main_window(const QString& path){
    auto data=retas::make_document(200,160);data.active_plane()->raster->set_pixel(20,20,red);
    retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));
    paintman::MainWindow window;window.show();
    QAction* pencil{};for(auto* item:window.findChildren<QAction*>())if(item->data().toString()=="PNCL")pencil=item;check(pencil,"bootstrap fixture selects the production Pencil tool before opening");pencil->trigger();window.open_file(path);drain();
    auto* canvas=window.active_canvas();canvas->set_view_transform(1,{});canvas->setFocus();drain();
    QToolButton* button{};for(auto* candidate:window.findChildren<QToolButton*>())if(candidate->defaultAction()&&candidate->defaultAction()->data().toString()=="LYMV")button=candidate;
    check(button,"tool palette exposes the LYMV action");button->click();
    check(canvas->tool=="LYMV"&&dynamic_cast<paintman::LayerMoveOptions*>(window.findChild<QWidget*>("layer-move-options")),"tool action routes to the dedicated parameter provider");
    canvas->setFocus();key(canvas,QEvent::KeyPress,Qt::Key_B,Qt::NoModifier,false,"b");
    check(canvas->tool=="BRSH","fixture switches to a different tool through the actual shortcut filter");
    check(canvas->document->attached_temporary_layers()&&canvas->document->attached_temporary_layers()->vector->common.depth==8,"MainWindow bootstraps PNCL-depth8 carrier at document entry before a later Brush bind");
    canvas->brush_tool_settings.sampling_on=1;const auto press=canvas->document_to_viewport().map(QPointF(20,70)),move=canvas->document_to_viewport().map(QPointF(80,70));
    mouse(canvas,QEvent::MouseButtonPress,press);mouse(canvas,QEvent::MouseMove,move);check(!retas::decode_vector_line_archive(*canvas->document->attached_temporary_layers()->vector).models.empty(),"public Brush owns a real sampled RV before tool handoff");
    key(canvas,QEvent::KeyPress,Qt::Key_I,Qt::NoModifier,false,"i");check(canvas->tool=="LYMV","I selects the enabled LYMV handler through native shortcut profile routing");
    const auto flushed=canvas->document->attached_temporary_layers();check(flushed&&retas::decode_vector_line_archive(*flushed->vector).models.empty()&&flushed->raster->planes[0].raster->tiles.empty()&&flushed->vector->common.depth==8&&!canvas->document->can_undo(),"actual shortcut handoff flushes the producer while retaining bootstrap carrier depth and geometry");
    auto* cycle=action(window,"SHORTCUT_TOOLOPTION_CHANGE_EDITTARGET");check(cycle->isEnabled(),"public 2504 is available for Layer Move");
    cycle->trigger();check(canvas->layer_move_settings.target==retas::LayerMoveTarget::Grid,"parameter command publishes Grid mode to the Canvas");
    cycle->trigger();cycle->trigger();check(canvas->layer_move_settings.target==retas::LayerMoveTarget::SelectedLayers,"public target cycle returns to raster layer movement");
    // Use view-relative input and release at the final delivered position.
    const auto start=canvas->document_to_viewport().map(QPointF(30,30));
    mouse(canvas,QEvent::MouseButtonPress,start);mouse(canvas,QEvent::MouseMove,start+QPointF(10,5));mouse(canvas,QEvent::MouseButtonRelease,start+QPointF(10,5));
    const auto owner=canvas->document;check(owner->data.composite_pixel(30,25)==red&&owner->can_undo(),"real MainWindow selection and provider reach the live raster move handler");
    const auto phase=canvas->layer_move_phase;const auto point=phase->point;
    action(window,"WINDOW_NEWCELWINDOW")->trigger();drain();
    check(window.active_canvas()->document==owner&&window.active_canvas()->layer_move_phase==phase&&phase->point==point,
          "new document views share the live tool phase without resetting it");
    action(window,"EDIT_UNDO")->trigger();check(owner->data.composite_pixel(20,20)==red&&!owner->can_undo(),"public Undo replays the moved document shared by both views");
    auto* active=window.active_canvas();const auto active_start=active->document_to_viewport().map(QPointF(30,30));
    mouse(active,QEvent::MouseButtonPress,active_start);mouse(active,QEvent::MouseMove,active_start+QPointF(10,5));
    action(window,"VIEW_WHOLE")->trigger();
    check(active->document_handoff_ready()&&!owner->can_undo()&&owner->can_redo()&&owner->data.composite_pixel(20,20)==red,
          "public Whole View settles the live move before applying fit");
    const auto provider_start=active->document_to_viewport().map(QPointF(30,30));
    mouse(active,QEvent::MouseButtonPress,provider_start);mouse(active,QEvent::MouseMove,provider_start+QPointF(10,5));
    QPointer<paintman::LayerMoveOptions> provider=dynamic_cast<paintman::LayerMoveOptions*>(window.findChild<QWidget*>("layer-move-options"));
    const auto original_notify=active->pixels_changed;
    active->pixels_changed=[&](QRect damage){active->pixels_changed=original_notify;original_notify(damage);delete provider.data();};
    cycle->trigger();active->refresh();
    check(!provider&&active->document_handoff_ready()&&!cycle->isEnabled()&&!owner->can_undo(),
          "provider destruction during rollback cannot leave a stale MainWindow parameter pointer");
}
void grid_menu_reentry(const QString& path){
    for(const int kind:{0,1,2}){
        auto window=std::make_unique<paintman::MainWindow>();window->open_file(path);drain();
        const QPointer<paintman::Canvas> canvas(window->active_canvas());const auto owner=canvas->document;
        canvas->tool="LYMV";canvas->set_layer_move_settings({retas::LayerMoveTarget::Grid});canvas->set_grid_visible(true);
        retas::move_grid(owner->grid,1,0);owner->commit_grid_move({0,0},"committed Grid move");canvas->refresh();
        const auto start=canvas->document_to_viewport().map(QPointF(30,30));
        mouse(canvas,QEvent::MouseButtonPress,start);mouse(canvas,QEvent::MouseMove,start+QPointF(10,5));
        bool called=false;
        canvas->pixels_changed=[&](QRect){
            canvas->pixels_changed={};called=true;
            if(kind==0){window.reset();return;}
            if(kind==1){canvas->document=std::make_shared<retas::Document>(retas::make_document(200,160));return;}
            canvas->tool="HAND";mouse(canvas,QEvent::MouseButtonPress,{70,60},Qt::NoModifier,Qt::MiddleButton);
        };
        action(*window,"EDIT_UNDO")->trigger();
        check(called&&owner->grid.origin==std::array<int,2>{1,0}&&owner->can_undo()&&!owner->can_redo()&&!owner->modified(),
              "public Undo aborts after Grid cancellation callback deletes, rebinds or starts a new gesture");
        if(kind==0)check(!window&&!canvas,"Grid cancellation can destroy its MainWindow without a dangling Undo target");
        if(kind==1)check(canvas&&canvas->document!=owner&&canvas->document_handoff_ready(),"Grid cancellation's replacement document survives the obsolete Undo");
        if(kind==2){
            check(canvas&&!canvas->document_handoff_ready(),"Grid cancellation's new HAND owns input after the obsolete Undo");
            mouse(canvas,QEvent::MouseButtonRelease,{70,60},Qt::NoModifier,Qt::MiddleButton);
            action(*window,"EDIT_UNDO")->trigger();
            check(owner->grid.origin==std::array<int,2>{}&&!owner->can_undo()&&!owner->modified(),"a later stable public Undo replays only the previously committed Grid item");
        }
    }
}
void guide_main_window(const QString& path){
    paintman::MainWindow window;window.show();window.open_file(path);drain();
    const QPointer<paintman::Canvas> original=window.active_canvas();const auto owner=original->document;
    owner->guide.records={{{40,0,144},1,0},{{60,0,144},0,0}};owner->guide.enabled=false;
    action(window,"WINDOW_NEWCELWINDOW")->trigger();auto* active=window.active_canvas();
    check(active!=original&&active->guide_visible&&original->guide_visible&&!owner->guide.enabled,"fresh duplicate Guide visibility does not project onto the existing shared gate");
    action(window,"WINDOW_TILE_HORZ")->trigger();drain();
    const auto before=original->grab().toImage();action(window,"VIEW_GUIDE")->trigger();drain();
    check(action(window,"VIEW_GUIDE")->isChecked()&&owner->guide.enabled&&original->grab().toImage()!=before,"public Guide display enables the shared support and refreshes a visible sibling");
    for(auto* candidate:window.findChildren<QToolButton*>())if(candidate->defaultAction()&&candidate->defaultAction()->data().toString()=="LYMV"){candidate->click();break;}
    auto* cycle=action(window,"SHORTCUT_TOOLOPTION_CHANGE_EDITTARGET");cycle->trigger();cycle->trigger();
    check(active->layer_move_settings.target==retas::LayerMoveTarget::Guide&&original->layer_move_settings.target==retas::LayerMoveTarget::Guide,"public provider cycle reaches Guide in every shared view");
    active->set_view_transform(1,{});active->setFocus();drain();const auto rendered=original->rendered_pixels;
    const auto shared_before=original->grab().toImage();key(active,QEvent::KeyPress,Qt::Key_Right);
    check(owner->guide.origin==std::array<int,2>{1,0}&&original->grab().toImage()!=shared_before
        &&original->rendered_pixels==rendered,"Guide live nudge refreshes shared overlay without recompositing sibling artwork");
    key(active,QEvent::KeyRelease,Qt::Key_Right);check(owner->can_undo()&&!owner->modified(),"public Guide arrow group commits a clean runtime item");
    action(window,"VIEW_GUIDE")->trigger();check(!active->guide_visible&&original->guide_visible&&owner->guide.enabled,"hiding Guide changes only the initiating view flag");
    action(window,"EDIT_UNDO")->trigger();check(owner->guide.origin==std::array<int,2>{}&&!owner->modified(),"public Undo replays Guide movement while its active view is hidden");
    action(window,"EDIT_REDO")->trigger();check(owner->guide.origin==std::array<int,2>{1,0}&&!owner->modified(),"public Redo restores Guide movement shared by both views");
}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);app.setOrganizationName("retas-contracts");app.setApplicationName("layer-move-gesture");
    QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{pointer();actual_attached_lifecycle();phase_and_keyboard();constrain();cancellation();grid_target();guide_target();reentry();oriented_move();quantized_move();orientation_reentry();shared_views();main_window(temp.path()+"/move.cel");grid_menu_reentry(temp.path()+"/move.cel");guide_main_window(temp.path()+"/move.cel");
        std::cout<<checks<<" layer-move gesture checks passed\n";return 0;
    }catch(const std::exception& error){std::cerr<<"after "<<checks<<" checks: "<<error.what()<<'\n';return 1;}
}
