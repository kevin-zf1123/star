#include "main_window.hpp"
#include "options/select_lasso_options.hpp"
#include "platform_paths.hpp"
#include "retas/tga.hpp"
#include "retas/floating.hpp"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QSettings>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
void mouse(paintman::Canvas& canvas,QEvent::Type type,QPointF doc,Qt::KeyboardModifiers modifiers=Qt::NoModifier,Qt::MouseButton button=Qt::LeftButton,bool held=true){
    const auto p=canvas.document_to_viewport().map(doc);QMouseEvent event(type,p,p,p,type==QEvent::MouseMove?Qt::NoButton:button,
        type==QEvent::MouseButtonRelease||!held?Qt::NoButton:button,modifiers);QApplication::sendEvent(&canvas,&event);
}
void key(paintman::Canvas& canvas,int code,Qt::KeyboardModifiers modifiers=Qt::NoModifier,const char* text=""){QKeyEvent event(QEvent::KeyPress,code,modifiers,QString::fromUtf8(text));QApplication::sendEvent(&canvas,&event);}
void click(paintman::Canvas& canvas,QPointF p,Qt::KeyboardModifiers modifiers=Qt::NoModifier){mouse(canvas,QEvent::MouseButtonPress,p,modifiers);mouse(canvas,QEvent::MouseButtonRelease,p,modifiers);}
void setup(paintman::Canvas& canvas,bool freehand=true){canvas.resize(240,240);canvas.set_view_transform(1,{});canvas.tool="SLLA";canvas.select_lasso_settings={};canvas.select_lasso_settings.lasso=freehand;canvas.error=[](QString message){throw std::runtime_error(message.toStdString());};}
void square(paintman::Canvas& canvas,QPointF start={4,4},QPointF end={16,16},Qt::KeyboardModifiers modifiers=Qt::NoModifier){
    mouse(canvas,QEvent::MouseButtonPress,start,modifiers);mouse(canvas,QEvent::MouseMove,{end.x(),start.y()},modifiers);
    mouse(canvas,QEvent::MouseMove,end,modifiers);mouse(canvas,QEvent::MouseButtonRelease,{start.x(),end.y()},modifiers);
}
std::shared_ptr<retas::Document> owner(int depth=32){return std::make_shared<retas::Document>(retas::make_document(32,24,depth));}
QAction* action(paintman::MainWindow& window,const char* name){auto* result=window.findChild<QAction*>(name);check(result,"lasso public action exists");return result;}
void creation_and_history(){
    for(int depth:{32,64}){
        auto doc=owner(depth);paintman::Canvas canvas(doc),peer(doc);setup(canvas);setup(peer);const auto bytes=retas::encode_cel(doc->data);
        mouse(canvas,QEvent::MouseButtonPress,{4,4});mouse(canvas,QEvent::MouseMove,{16,4});mouse(canvas,QEvent::MouseMove,{16,16});
        check(!canvas.document_handoff_ready()&&!doc->region_selection.active()&&!doc->can_undo()&&!peer.selection(),"lasso preview remains local and uncommitted until release");
        mouse(canvas,QEvent::MouseButtonRelease,{4,16});
        check(canvas.document_handoff_ready()&&doc->region_selection.state==retas::SelectionLayerState::Mask&&doc->region_selection.bounds==retas::Rect{4,4,13,13},"sampled lasso commits a carrier-local mask with vertex max-plus-one bounds");
        check(doc->region_selection.contains_document(4,4)&&doc->region_selection.contains_document(15,15)&&!doc->region_selection.contains_document(16,10)
            &&!doc->region_selection.contains_document(10,16)&&peer.selection()==canvas.selection(),"flag0 lasso excludes right/bottom pixels and reaches every shared view");
        check(doc->can_undo()&&!doc->modified()&&retas::encode_cel(doc->data)==bytes,"lasso owns selection history without changing artwork or saved CEL bytes");
        const auto selected=doc->region_selection;doc->undo();check(!doc->region_selection.active()&&!doc->can_undo()&&doc->can_redo(),"single lasso undo restores cleared selection");doc->redo();check(doc->region_selection==selected,"lasso redo restores exact mask, bounds, origin and carrier dimensions");
        doc->undo();mouse(canvas,QEvent::MouseButtonPress,{1,1});mouse(canvas,QEvent::MouseButtonRelease,{10,10});
        check(!doc->can_undo()&&doc->can_redo()&&canvas.document_handoff_ready(),"fewer than three samples cancel without consuming redo");
        doc->data.active_plane()->raster.reset();square(canvas);check(doc->can_undo()&&doc->region_selection.contains_document(10,10),"ordinary SLLA does not require an editable artwork plane");
    }
    auto doc=owner();doc->set_region_selection(retas::cleared_selection({7,-3},{40,28}));paintman::Canvas canvas(doc);setup(canvas);square(canvas,{10,5},{20,15});
    check(doc->region_selection.origin==std::array<int,2>{7,-3}&&doc->region_selection.carrier_size==std::array<int,2>{40,28}
        &&doc->region_selection.bounds==retas::Rect{3,8,11,11}&&doc->region_selection.contains_document(10,5)&&!doc->region_selection.contains_document(20,10),"SLLA temp storage follows expanded carrier dimensions and subtracts selection origin once");
}
void combinations_and_types(){
    for(int mode=0;mode<4;++mode){
        auto doc=owner();doc->set_region_selection(retas::rectangle_selection({2,2,12,12},{},{32,24}));paintman::Canvas canvas(doc);setup(canvas);canvas.select_lasso_settings.create_type=mode;
        square(canvas,{10,0},{22,12});const auto& result=doc->region_selection;
        check(result.contains_document(4,4)==(mode==1||mode==2)&&result.contains_document(12,4)==(mode!=2)&&result.contains_document(18,4)==(mode==0||mode==1),"four persisted combine modes produce Replace/Add/Subtract/Intersect pixels");
    }
    for(const auto modifiers:{Qt::KeyboardModifiers(Qt::ShiftModifier),Qt::KeyboardModifiers(Qt::AltModifier),Qt::KeyboardModifiers(Qt::ShiftModifier|Qt::AltModifier)}){
        auto doc=owner();doc->set_region_selection(retas::rectangle_selection({2,2,12,12},{},{32,24}));paintman::Canvas canvas(doc);setup(canvas);
        square(canvas,{10,0},{22,12},modifiers);const auto& result=doc->region_selection;const bool subtract=modifiers==Qt::AltModifier,intersect=modifiers==(Qt::ShiftModifier|Qt::AltModifier);
        check(result.contains_document(4,4)==!intersect&&result.contains_document(12,4)==!subtract&&result.contains_document(18,4)==(!subtract&&!intersect),"initial modifiers override persisted mode while retaining the original capture kind");
    }
    for(int type=0;type<4;++type){
        auto doc=owner();doc->data.active_plane()->raster->set_pixel(10,10,retas::Pixel::rgba8(200,30,60));paintman::Canvas canvas(doc);setup(canvas);canvas.select_lasso_settings.validation_mode=type;
        square(canvas,{-2,-2},{34,26});
        check(doc->can_undo()&&doc->region_selection.contains_document(10,10)==(type!=2)&&doc->region_selection.contains_document(4,4)==(type!=3),"all four selection types route to actual source-aware raster validation");
    }
}
void polyline_modes(){
    auto doc=owner();paintman::Canvas canvas(doc);setup(canvas,false);
    click(canvas,{4,4});click(canvas,{20,4});mouse(canvas,QEvent::MouseMove,{20,20},Qt::NoModifier,Qt::LeftButton,false);
    check(!canvas.document_handoff_ready()&&!doc->can_undo(),"polyline release and hover retain capture without committing the dangling endpoint");
    click(canvas,{20,20});click(canvas,{4,20});key(canvas,Qt::Key_Return);
    check(canvas.document_handoff_ready()&&doc->can_undo()&&doc->region_selection.contains_document(10,10),"Enter closes a retained polyline point ring");doc->undo();
    click(canvas,{4,4});click(canvas,{20,4});click(canvas,{20,20});click(canvas,{4,20});key(canvas,Qt::Key_Escape);key(canvas,Qt::Key_Return);
    check(doc->region_selection.contains_document(16,10)&&!doc->region_selection.contains_document(5,18),"Escape removes the last polyline vertex rather than discarding the whole ring");doc->undo();
    click(canvas,{4,4});mouse(canvas,QEvent::MouseButtonPress,{4,4},Qt::NoModifier,Qt::RightButton);check(canvas.document_handoff_ready()&&doc->can_redo()&&!doc->can_undo(),"right click cancels a one-point ring without changing redo");
    click(canvas,{4,4});click(canvas,{20,4});click(canvas,{20,20});click(canvas,{4,20});mouse(canvas,QEvent::MouseButtonDblClick,{28,22});
    check(doc->region_selection.bounds==retas::Rect{4,4,17,17}&&!doc->region_selection.contains_document(25,20),"double click closes without appending its own extra sample");doc->undo();
    click(canvas,{4,4});click(canvas,{20,4});click(canvas,{20,20});click(canvas,{4,20});click(canvas,{5,5});
    check(canvas.document_handoff_ready()&&doc->region_selection.bounds==retas::Rect{4,4,17,17},"clicking within eight viewport pixels of the first vertex closes without adding another point");doc->undo();
    click(canvas,{4,4});click(canvas,{20,4});click(canvas,{20,20});canvas.select_lasso_settings.lasso=1;
    mouse(canvas,QEvent::MouseMove,{4,20},Qt::NoModifier,Qt::LeftButton,false);check(!doc->can_undo()&&!canvas.document_handoff_ready(),"first hover after live Lasso change refreshes the mode after its old dangling-endpoint update");
    mouse(canvas,QEvent::MouseMove,{4,20},Qt::NoModifier,Qt::LeftButton,false);check(doc->can_undo()&&canvas.document_handoff_ready(),"next sampled hover closes the retained ring without appending the hover point");
}
void moves_and_lifetime(){
    auto doc=owner();auto initial=retas::rectangle_selection({4,4,8,8},{},{32,24});initial.carrier_dpi=144;doc->set_region_selection(initial);paintman::Canvas canvas(doc);setup(canvas);
    mouse(canvas,QEvent::MouseButtonPress,{6,6});check(doc->can_undo()&&!doc->modified()&&!canvas.document_handoff_ready()&&doc->region_selection.bounds==initial.bounds,"selection move records history at begin and does not expand a stationary carrier");
    key(canvas,Qt::Key_Escape);check(!canvas.document_handoff_ready(),"held native pointer session ignores Escape");mouse(canvas,QEvent::MouseButtonRelease,{8,6});
    check(canvas.document_handoff_ready()&&doc->region_selection.document_bounds()==retas::Rect{6,4,8,8}&&doc->region_selection.carrier_size==std::array<int,2>{288,24}
        &&doc->region_selection.origin==std::array<int,2>{-254,0},"release applies final selection delta with left tile padding and compensated carrier origin");
    doc->undo();check(doc->region_selection==initial&&!doc->can_undo(),"selection move undo restores original carrier dimensions and bounds");
    mouse(canvas,QEvent::MouseButtonPress,{6,6});mouse(canvas,QEvent::MouseButtonRelease,{6,6});check(doc->can_undo()&&doc->region_selection==initial,"zero-displacement selection move retains its history item");doc->undo();
    auto offset=retas::rectangle_selection({0,0,4,4},{10,0},{32,24});doc->set_region_selection(offset);mouse(canvas,QEvent::MouseButtonPress,{11,1});
    check(doc->region_selection.carrier_size==offset.carrier_size&&doc->region_selection.origin==offset.origin,"begin does not run zero-delta carrier expansion on an offset surface");canvas.cancel_gesture();
    for(bool replace:{false,true}){
        auto owner_doc=owner();owner_doc->set_region_selection(retas::full_selection(32,24));auto* view=new paintman::Canvas(owner_doc);setup(*view);QPointer<paintman::Canvas> alive(view);
        const auto newer=retas::rectangle_selection({20,2,2,2},{},{32,24});view->changed=[&]{if(replace)owner_doc->set_region_selection(newer);delete view;};
        mouse(*view,QEvent::MouseButtonPress,{6,6});
        check(!alive&&owner_doc->can_undo()&&!owner_doc->modified()&&(replace?owner_doc->region_selection==newer:owner_doc->region_selection.state==retas::SelectionLayerState::Mask),"synchronous destruction finalizes owned FullPlane move but never overwrites a newer selection");
    }
    auto callbacks=owner();paintman::Canvas view(callbacks);setup(view);int errors{};view.error=[&](QString){++errors;};view.changed=[&]{view.changed={};mouse(view,QEvent::MouseButtonPress,{22,2});throw std::runtime_error("callback");};
    square(view);check(errors==1&&!view.document_handoff_ready()&&callbacks->can_undo(),"throwing selection notification preserves a newly started lasso session");view.cancel_gesture();
    for(bool moving:{false,true}){
        auto finish_owner=owner();auto* finish_view=new paintman::Canvas(finish_owner);setup(*finish_view);QPointer<paintman::Canvas> alive(finish_view);
        if(moving){finish_owner->set_region_selection(initial);mouse(*finish_view,QEvent::MouseButtonPress,{6,6});}
        finish_view->changed=[&]{delete finish_view;};
        if(moving)mouse(*finish_view,QEvent::MouseButtonRelease,{8,6});else square(*finish_view);
        check(!alive&&finish_owner->can_undo()&&finish_owner->region_selection.active()&&!finish_owner->modified(),"terminal selection notification can delete the view after publication without losing history");
    }
    callbacks->set_region_selection({});view.tool="SLLA";view.changed=[&]{view.changed={};view.tool="HAND";mouse(view,QEvent::MouseButtonPress,{20,20});throw std::runtime_error("hand callback");};
    square(view);check(errors==2&&view.tool=="HAND"&&!view.document_handoff_ready(),"throwing terminal notification leaves a newly started hand gesture active");view.cancel_gesture();
}
void provider_and_menu(const QString& path){
    paintman::SelectLassoOptions provider;auto saved=provider.settings();check(saved==retas::SelectLassoSettings{},"SLLA provider exposes all seven native defaults");
    saved.expand_on=7;saved.expand_mm=.375;saved.expand_px=9;provider.set_settings(saved);for(int mode:{1,2,3,0}){
        check(provider.execute_option(2503).applied&&provider.settings().create_type==mode,"selection shortcut cycles all four persisted CreateType states");
    }
    check(provider.option_state(2502)==1&&provider.option_state(2517)==1&&provider.option_state(2521)==2&&!provider.execute_option(2521).handled,"SLLA provider owns only its three native option commands");
    paintman::SelectLassoOptions reloaded;check(reloaded.settings()==provider.settings()&&reloaded.settings().expand_on==7&&reloaded.settings().expand_mm==.375,"provider round trip preserves latent expansion fields independently of active controls");
    provider.set_settings({});
    paintman::MainWindow window;window.show();window.open_file(path);drain();auto* canvas=window.active_canvas();check(canvas,"SLLA production fixture opens");canvas->error=[](QString){};canvas->set_view_transform(1,{});canvas->setFocus();
    key(*canvas,Qt::Key_R,Qt::NoModifier,"r");check(canvas->tool=="SLLA","native R shortcut reaches actual lasso controller");
    auto* controls=dynamic_cast<paintman::SelectLassoOptions*>(window.findChild<QWidget*>("select-lasso-options"));
    check(controls&&window.findChild<QTabWidget*>("tool-options-tabs")->currentWidget()==controls,"selecting SLLA reveals its independent options panel");
    action(window,"SHORTCUT_TOOLOPTION_CHANGE_SELECT")->trigger();check(canvas->select_lasso_settings.create_type==1,"public combine option reaches persistent provider and Canvas");
    action(window,"SHORTCUT_TOOLOPTION_CHANGE_FORM")->trigger();check(!canvas->select_lasso_settings.lasso,"public form option toggles to polyline without changing another provider");
    click(*canvas,{4,4});click(*canvas,{20,4});check(!canvas->document_handoff_ready(),"production retained polyline is pending for document operations");
    action(window,"EDIT_SELECTALL")->trigger();check(canvas->document_handoff_ready()&&canvas->document->region_selection.state==retas::SelectionLayerState::FullPlane,"selection menu settles an old polyline before publishing its own state");
    action(window,"EDIT_UNDO")->trigger();check(!canvas->document->region_selection.active(),"settled polyline never adds an extra selection history entry");
    canvas->document->set_region_selection(retas::rectangle_selection({4,4,8,8},{},{32,24}));controls->set_settings({});controls->changed();mouse(*canvas,QEvent::MouseButtonPress,{6,6});
    key(*canvas,Qt::Key_B,Qt::NoModifier,"b");check(canvas->tool=="SLLA"&&!canvas->document_handoff_ready(),"held SLLA suppresses application tool hotkeys as the native pointer pump does");
    action(window,"EDIT_UNDO")->trigger();check(canvas->document_handoff_ready()&&canvas->document->region_selection.bounds==retas::Rect{4,4,8,8},"programmatic Undo settles a held selection move before replay");
    auto document=canvas->document;document->data.layers[0].common.flags[2]=1;document->data.active_plane()->common.flags[2]=1;
    document->data.active_plane()->raster->set_pixel(6,6,retas::Pixel::rgba8(0,255,0));canvas->refresh();
    action(window,"SHORTCUT_TOOLOPTION_TOGGLE_MOVEIMAGE")->trigger();
    check(canvas->select_lasso_settings.move_image&&window.findChild<QCheckBox*>("select-lasso-move-image")->isChecked(),"public MoveImage command enables the persisted production control");
    auto* peer=canvas;action(window,"WINDOW_NEWCELWINDOW")->trigger();canvas=window.active_canvas();canvas->set_view_transform(1,{});
    check(canvas!=peer&&canvas->document==document&&canvas->select_lasso_settings.move_image,"new shared view inherits MoveImage provider state");
    mouse(*canvas,QEvent::MouseButtonPress,{6,6});mouse(*canvas,QEvent::MouseButtonRelease,{9,6});
    check(document->has_floating_selection()&&document->floating_selection()->delta==std::array<int,2>{3,0}
        &&canvas->display_cache()==peer->display_cache()&&canvas->display_cache().pixel(9,6)==qRgba(0,255,0,255),"production shared-view callbacks publish actual MoveImage pixels after release");
    action(window,"EDIT_UNDO")->trigger();check(!document->has_floating_selection()&&document->data.active_plane()->raster->pixel(6,6)==retas::Pixel::rgba8(0,255,0)
        &&canvas->display_cache()==peer->display_cache(),"production Undo restores the source and both shared view caches");
    action(window,"EDIT_REDO")->trigger();check(document->has_floating_selection()&&document->floating_selection()->delta==std::array<int,2>{3,0}
        &&canvas->display_cache()==peer->display_cache(),"production Redo restores the completed floating movement without extra settlement");
}
std::shared_ptr<retas::Document> pending_content(){
    auto doc=owner();doc->data.layers[0].common.flags[2]=1;doc->data.active_plane()->common.flags[2]=1;
    doc->data.active_plane()->raster->set_pixel(8,8,retas::Pixel::rgba8(255,0,0));
    doc->set_region_selection(retas::rectangle_selection({6,6,5,5},{},{32,24}));doc->begin_floating_selection_move("capture");doc->move_floating_selection(8,0);return doc;
}
void image_move_sessions(){
    const auto red=retas::Pixel::rgba8(255,0,0,128);
    for(int depth:{32,64})for(bool masked:{false,true})for(bool paint_mono:{false,true}){
        auto doc=owner(depth);doc->data.layers[0].common.flags[2]=1;doc->data.active_plane()->common.flags[2]=1;
        if(paint_mono){doc->data.layers[0].family=0x11000800;doc->data.active_plane()->family=0x12100001;}
        doc->data.active_plane()->raster->set_pixel(8,8,red);
        auto initial=retas::rectangle_selection({6,6,5,5},{},{32,24});initial.carrier_dpi=144;
        if(masked){auto mask=std::make_shared<retas::BinaryMask>(32,24);mask->set(8,8);initial.state=retas::SelectionLayerState::Mask;initial.mask=std::move(mask);}
        doc->set_region_selection(initial);paintman::Canvas canvas(doc),peer(doc);setup(canvas);setup(peer);canvas.select_lasso_settings.move_image=1;
        QRect damage;canvas.pixels_changed=[&](QRect value){damage=value;};
        mouse(canvas,QEvent::MouseButtonPress,{8,8});const auto payload=doc->floating_selection();
        check(payload&&!doc->data.active_plane()->raster->pixel(8,8).a&&doc->modified()&&!canvas.document_handoff_ready(),"MoveImage1 captures source content and its history only after preview admission");
        check(canvas.display_cache()==peer.display_cache()&&qAlpha(peer.display_cache().pixel(8,8))==128,"capture publishes floating pixels to the initiating and shared view");
        mouse(canvas,QEvent::MouseButtonRelease,{12,8});
        check(canvas.document_handoff_ready()&&doc->has_floating_selection()&&doc->floating_selection()->layers==payload->layers
            &&doc->floating_selection()->delta==std::array<int,2>{4,0},"release retains the live payload and final delta without materializing it");
        check(damage==QRect(6,6,9,5)&&!qAlpha(canvas.display_cache().pixel(8,8))&&canvas.display_cache().pixel(12,8)==qRgba(255,paint_mono?127:191,paint_mono?127:191,128)
            &&canvas.display_cache()==peer.display_cache(),"image movement redraws the old/new frame union with the correct helper kind");
        canvas.select_lasso_settings.move_image=0;mouse(canvas,QEvent::MouseButtonPress,{12,8});mouse(canvas,QEvent::MouseButtonRelease,{14,8});
        check(doc->floating_selection()->layers==payload->layers&&doc->floating_selection()->delta==std::array<int,2>{6,0},"an existing floater moves again even after MoveImage is disabled, without recapturing it");
        doc->undo();canvas.refresh();peer.refresh();check(doc->has_floating_selection()&&doc->floating_selection()->delta==std::array<int,2>{4,0},"second drag has offset-only undo");
        doc->undo();canvas.refresh();peer.refresh();check(!doc->has_floating_selection()&&doc->data.active_plane()->raster->pixel(8,8)==red&&!doc->can_undo(),"first drag undo restores cut content and consumes only the capture history item");
        doc->redo();canvas.refresh();peer.refresh();check(doc->has_floating_selection()&&doc->floating_selection()->delta==std::array<int,2>{4,0}&&canvas.display_cache()==peer.display_cache(),"redo restores the first completed floating drag and its shared preview");
    }
    auto empty=owner();empty->data.layers[0].common.flags[2]=0;empty->set_region_selection(retas::rectangle_selection({6,6,5,5},{},{32,24}));
    paintman::Canvas selection_only(empty);setup(selection_only);selection_only.select_lasso_settings.move_image=1;
    mouse(selection_only,QEvent::MouseButtonPress,{8,8});mouse(selection_only,QEvent::MouseButtonRelease,{10,8});
    check(!empty->has_floating_selection()&&!empty->modified()&&empty->can_undo()&&empty->region_selection.document_bounds()==retas::Rect{8,6,5,5},"no eligible image source still admits the native selection-only movement history");
    auto all=owner();all->data.layers[0].common.flags[2]=1;all->data.active_plane()->common.flags[2]=1;all->data.active_plane()->raster->set_pixel(8,8,red);all->set_region_selection(retas::full_selection(32,24));
    paintman::Canvas stationary(all);setup(stationary);stationary.select_lasso_settings.move_image=1;click(stationary,{8,8});
    check(stationary.document_handoff_ready()&&all->has_floating_selection()&&all->floating_selection()->delta==std::array<int,2>{}
        &&all->region_selection.state==retas::SelectionLayerState::Mask&&all->region_selection.mask,"stationary MoveImage capture retains history/payload and normalizes the owned FullPlane selection on release");
}
void image_move_failures_and_callbacks(){
    auto doc=owner();doc->data.layers[0].common.flags[2]=1;doc->data.active_plane()->common.flags[2]=1;doc->data.active_plane()->raster->set_pixel(8,8,retas::Pixel::rgba8(255,0,0));
    doc->set_region_selection(retas::rectangle_selection({6,6,5,5},{},{32,24}));
    auto unsupported=retas::make_document(32,24,24).layers.front();unsupported.common.flags[2]=0;doc->data.layers.push_back(unsupported);
    paintman::Canvas denied(doc);setup(denied);doc->data.layers.back().planes[0].raster->color_order=1;denied.select_lasso_settings.move_image=1;int errors{};denied.error=[&](QString){++errors;};const auto before=retas::encode_cel(doc->data);
    mouse(denied,QEvent::MouseButtonPress,{8,8});check(errors==1&&denied.document_handoff_ready()&&!doc->has_floating_selection()&&!doc->can_undo()&&!doc->modified()&&retas::encode_cel(doc->data)==before,"failed preview admission leaves original pixels, history and dirty state untouched");
    for(bool terminal:{false,true}){
        auto model=pending_content();auto* view=new paintman::Canvas(model);paintman::Canvas peer(model);setup(*view);setup(peer);QPointer<paintman::Canvas> alive(view);
        mouse(*view,QEvent::MouseButtonPress,{16,8});view->pixels_changed=[&](QRect){delete view;};
        mouse(*view,terminal?QEvent::MouseButtonRelease:QEvent::MouseMove,{18,8});
        check(!alive&&model->has_floating_selection()&&model->floating_selection()->delta==std::array<int,2>{10,0}&&qAlpha(peer.display_cache().pixel(18,8))==255,"image damage notification can delete its Canvas after shared publication without losing the moved payload");
    }
    auto model=pending_content();paintman::Canvas canvas(model),peer(model);setup(canvas);setup(peer);
    mouse(canvas,QEvent::MouseButtonPress,{16,8});const auto rendered=canvas.rendered_pixels;
    mouse(canvas,QEvent::MouseMove,{500,8});check(!qAlpha(canvas.display_cache().pixel(16,8))&&canvas.display_cache()==peer.display_cache(),"moving entirely off-page clears the old preview in all views");
    mouse(canvas,QEvent::MouseMove,{18,8});check(canvas.rendered_pixels-rendered==50&&qAlpha(canvas.display_cache().pixel(18,8))==255,"returning from off-page redraws only clipped old/new frames rather than the whole travel distance");
    QEvent loss(QEvent::UngrabMouse);QApplication::sendEvent(&canvas,&loss);
    check(canvas.document_handoff_ready()&&model->has_floating_selection()&&model->floating_selection()->delta==std::array<int,2>{10,0},"capture loss releases the session while retaining its last valid floating position");
    mouse(canvas,QEvent::MouseButtonPress,{18,8});canvas.cancel_gesture();
    check(canvas.document_handoff_ready()&&model->has_floating_selection()&&model->floating_selection()->delta==std::array<int,2>{10,0},"cancel releases an image move at its last valid position instead of writing it back");
    mouse(canvas,QEvent::MouseButtonPress,{18,8});const auto newer=retas::rectangle_selection({25,3,2,2},{},{32,24});
    canvas.pixels_changed=[&](QRect){canvas.pixels_changed={};model->set_region_selection(newer);};canvas.error=[](QString){};
    mouse(canvas,QEvent::MouseMove,{20,8});mouse(canvas,QEvent::MouseButtonRelease,{21,8});
    check(canvas.document_handoff_ready()&&model->region_selection==newer&&model->floating_selection()->delta==std::array<int,2>{12,0},"a newer callback-owned selection cancels stale image movement without overwriting the new selection or offset");
    model=pending_content();paintman::Canvas release(model);setup(release);int reported{};release.error=[&](QString){++reported;};mouse(release,QEvent::MouseButtonPress,{16,8});
    release.changed=[&]{release.changed={};mouse(release,QEvent::MouseButtonPress,{25,3});throw std::runtime_error("new lasso after image release");};
    mouse(release,QEvent::MouseButtonRelease,{18,8});
    check(reported==1&&!release.document_handoff_ready()&&model->has_floating_selection()&&model->floating_selection()->delta==std::array<int,2>{10,0},"a throwing terminal notification may start a new lasso without the old image move clearing it");release.cancel_gesture();
}
void floating_selection_order(){
    auto doc=pending_content();paintman::Canvas canvas(doc),peer(doc);setup(canvas);setup(peer);canvas.select_lasso_settings.validation_mode=3;
    const auto previous=doc->region_selection;const auto floating=doc->floating_selection();const auto generation=doc->state_generation();
    click(canvas,{-2,-2});check(doc->floating_selection()==floating&&doc->state_generation()==generation&&canvas.document_handoff_ready(),"degenerate new lasso leaves pending content and history untouched");
    mouse(canvas,QEvent::MouseButtonPress,{-2,-2});mouse(canvas,QEvent::MouseMove,{34,-2});mouse(canvas,QEvent::MouseMove,{34,26});
    check(doc->floating_selection()==floating&&doc->state_generation()==generation,"new lasso collects points before settling pending floating content");
    mouse(canvas,QEvent::MouseButtonRelease,{-2,26});
    check(!doc->has_floating_selection()&&doc->region_selection.contains_document(16,8)&&!doc->region_selection.contains_document(8,8)
        &&doc->data.active_plane()->raster->pixel(16,8)==retas::Pixel::rgba8(255,0,0),"accepted lasso validates against the materialized destination instead of cut source pixels");
    check(qRed(canvas.view_cache().pixel(16,8))==255&&qAlpha(canvas.view_cache().pixel(16,8))==255
        &&canvas.view_cache()==peer.view_cache(),"accepted lasso refreshes the initiating and every shared pixel cache after materialization");
    doc->undo();check(doc->has_floating_selection()&&doc->region_selection==previous&&!doc->data.active_plane()->raster->pixel(16,8).a,"one undo restores both the old floating payload and old selection");
}
void floating_edit_barriers(){
    auto doc=pending_content();paintman::Canvas canvas(doc),peer(doc);setup(canvas);setup(peer);
    canvas.tool="BRSH";canvas.options.radius=1;canvas.pressure_enabled=false;canvas.options.color=retas::Pixel::rgba8(0,0,255);
    mouse(canvas,QEvent::MouseButtonPress,{18,10});
    check(!doc->has_floating_selection()&&doc->data.active_plane()->raster->pixel(16,8)==retas::Pixel::rgba8(255,0,0)
        &&qRed(peer.view_cache().pixel(16,8))==255&&qAlpha(peer.view_cache().pixel(8,8))==0,"ordinary brush settles and refreshes all shared views before its baseline is captured");
    mouse(canvas,QEvent::MouseButtonRelease,{18,10});doc->undo();
    check(!doc->has_floating_selection()&&doc->data.active_plane()->raster->pixel(16,8)==retas::Pixel::rgba8(255,0,0),"undo of the new stroke retains the independently settled floating pixels");
    doc->undo();check(doc->has_floating_selection(),"the preceding floating settlement is a separate undo step");
    for(bool layer_move:{false,true}){
        auto model=pending_content();auto* initiator=new paintman::Canvas(model);paintman::Canvas sibling(model);setup(*initiator);setup(sibling);
        initiator->tool=layer_move?"LYMV":"BRSH";initiator->layer_move_settings.target=retas::LayerMoveTarget::SelectedLayers;
        QPointer<paintman::Canvas> alive(initiator);
        sibling.changed=[&]{sibling.changed={};delete initiator;throw std::runtime_error("destroying refresh callback");};
        mouse(*initiator,QEvent::MouseButtonPress,{18,10});
        check(!alive&&!model->has_floating_selection()&&model->data.active_plane()->raster->pixel(16,8)==retas::Pixel::rgba8(255,0,0),"throwing shared refresh after deleting the initiating Canvas cannot return through a dangling ordinary/LYMV error handler");
    }
    for(bool layer_move:{false,true})for(int mutation=0;mutation<4;++mutation){
        auto model=pending_content();paintman::Canvas initiator(model),sibling(model);setup(initiator);setup(sibling);
        initiator.tool=layer_move?"LYMV":"BRSH";initiator.layer_move_settings.target=retas::LayerMoveTarget::SelectedLayers;
        const auto newer=retas::rectangle_selection({22,2,3,3},{},{32,24});
        sibling.changed=[&]{
            sibling.changed={};
            if(mutation==0)model->set_region_selection(newer);
            else if(mutation==1)model->set_region_selection(model->region_selection);
            else if(mutation==2)model->data.layers[0].current_plane=-1;
            else model->data.layers[0].common.flags[2]=0;
        };
        mouse(initiator,QEvent::MouseButtonPress,{18,10});
        check(initiator.document_handoff_ready()&&!model->has_floating_selection()
            &&model->data.active_plane()==(mutation==2?nullptr:&model->data.layers[0].planes[0])
            &&(mutation!=0||model->region_selection==newer),"ordinary/LYMV begin stops when refresh replaces selection, advances only its generation, changes target or changes selected membership");
        model->undo();check(model->has_floating_selection(),"stale begin adds no stroke or layer-move history after floating settlement");
    }
}

void stale_sessions_and_outline(){
    auto doc=owner();paintman::Canvas canvas(doc);setup(canvas);int errors{};canvas.error=[&](QString){++errors;};
    mouse(canvas,QEvent::MouseButtonPress,{4,4});mouse(canvas,QEvent::MouseMove,{16,4});mouse(canvas,QEvent::MouseMove,{16,16});
    const auto newer=retas::rectangle_selection({20,2,2,2},{},{32,24});doc->set_region_selection(newer);
    mouse(canvas,QEvent::MouseButtonRelease,{4,16});
    check(errors==1&&canvas.document_handoff_ready()&&doc->region_selection==newer&&!doc->can_undo(),"stale producer cannot overwrite a newer selection or create history");
    doc->set_region_selection(retas::full_selection(32,24));
    const auto red=retas::Pixel::rgba8(255,0,0);canvas.changed=[&]{canvas.changed={};doc->transact("paint during notification",[&](auto& data){data.active_plane()->raster->set_pixel(0,0,red);},retas::HistorySelection::PreserveCurrent);};
    mouse(canvas,QEvent::MouseButtonPress,{6,6});mouse(canvas,QEvent::MouseButtonRelease,{8,6});
    check(errors==2&&canvas.document_handoff_ready()&&doc->region_selection.state==retas::SelectionLayerState::Mask
        &&doc->region_selection.origin==std::array<int,2>{}&&doc->data.active_plane()->raster->pixel(0,0)==red,"unrelated pixel transaction invalidates further movement but finalizes the still-owned FullPlane selection");
    doc->set_region_selection({});canvas.select_lasso_settings.lasso=0;click(canvas,{4,4});click(canvas,{20,4});
    canvas.releaseMouse();QEvent loss(QEvent::UngrabMouse);QApplication::sendEvent(&canvas,&loss);
    check(canvas.document_handoff_ready()&&!doc->region_selection.active(),"explicit capture-loss event settles a retained polyline without publishing a partial mask");
    doc=std::make_shared<retas::Document>(retas::make_document(1024,1024));paintman::Canvas display(doc);setup(display);display.set_view_transform(.125,{});
    auto mask=std::make_shared<retas::BinaryMask>(1024,1024);for(int y=0;y<1024;++y)for(int x=y%2;x<1024;x+=2)mask->set(x,y);
    std::weak_ptr<const retas::BinaryMask> lifetime=mask;
    doc->set_region_selection({retas::SelectionLayerState::Mask,{0,0,1024,1024},{},mask,{1024,1024}});mask.reset();
    QImage first(display.size(),QImage::Format_ARGB32_Premultiplied);display.render(&first);QImage again(first.size(),first.format());display.render(&again);
    check(first==again&&!lifetime.expired(),"fragmented selection renders deterministically at viewport resolution without constructing per-source-pixel paths");
    doc->set_region_selection(retas::cleared_selection({}, {1024,1024}));display.render(&again);
    check(lifetime.expired()&&first!=again,"clearing selection releases the cached shared mask and removes its visible outline");
}
}
int main(int argc,char** argv){QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("SelectLassoUi");QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{creation_and_history();combinations_and_types();polyline_modes();moves_and_lifetime();image_move_sessions();image_move_failures_and_callbacks();floating_selection_order();floating_edit_barriers();stale_sessions_and_outline();const auto path=temp.filePath("lasso.tga");retas::write_file_atomic(paintman::native_path(path),retas::encode_tga(retas::Raster(32,24),{false,32}));provider_and_menu(path);
        std::cout<<checks<<" lasso UI checks passed\n";return 0;
    }catch(const std::exception& e){std::cerr<<"after "<<checks<<" checks: "<<e.what()<<'\n';return 1;}}
