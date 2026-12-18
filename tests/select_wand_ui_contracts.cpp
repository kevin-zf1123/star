#include "main_window.hpp"
#include "options/select_wand_options.hpp"
#include "platform_paths.hpp"
#include "retas/floating.hpp"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QSettings>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
int checks{};
void check(bool b,const char* message){++checks;if(!b)throw std::runtime_error(message);}
void drain(){for(int n=0;n<3;++n)QApplication::processEvents();}
void mouse(paintman::Canvas& c,QEvent::Type type,QPointF doc,Qt::KeyboardModifiers modifiers=Qt::NoModifier){const auto p=c.document_to_viewport().map(doc);
    QMouseEvent e(type,p,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,modifiers);QApplication::sendEvent(&c,&e);}
void key(paintman::Canvas& c,int code,const char* text=""){QKeyEvent e(QEvent::KeyPress,code,Qt::NoModifier,QString::fromUtf8(text));QApplication::sendEvent(&c,&e);}
void click(paintman::Canvas& c,QPointF p,Qt::KeyboardModifiers modifiers=Qt::NoModifier){mouse(c,QEvent::MouseButtonPress,p,modifiers);mouse(c,QEvent::MouseButtonRelease,p,modifiers);}
void setup(paintman::Canvas& c){c.resize(240,240);c.set_view_transform(1,{});c.tool="SLWD";c.error=[](QString){};}
auto owner(int depth=32){auto data=retas::make_document(32,24,depth);for(int y=0;y<24;++y)data.active_plane()->raster->set_pixel(16,y,retas::Pixel::rgba8(0,0,0));return std::make_shared<retas::Document>(data);}
void command(paintman::MainWindow& w,const char* id){auto* a=w.findChild<QAction*>(id);check(a&&a->isEnabled(),"Wand public command exists and is enabled");a->trigger();}
void click_and_combine(){
    for(int depth:{32,64}){
        auto d=owner(depth);paintman::Canvas c(d),peer(d);setup(c);setup(peer);int errors{};c.error=[&](QString){++errors;};const auto bytes=retas::encode_cel(d->data);
        click(c,{4,10});check(errors==0&&c.document_handoff_ready()&&d->region_selection.contains_document(2,2)&&!d->region_selection.contains_document(18,2)
            &&peer.selection()==c.selection(),"Wand click commits connected mask to every document view without polygon capture");
        check(d->can_undo()&&!d->modified()&&retas::encode_cel(d->data)==bytes,"click owns only selection history, leaving source CEL unchanged");const auto selected=d->region_selection;
        d->undo();check(!d->region_selection.active()&&!d->can_undo()&&d->can_redo(),"one undo removes click selection");d->redo();check(d->region_selection==selected,"redo restores exact Wand carrier and mask");
        d->undo();const auto generation=d->state_generation();click(c,{80,80});check(errors==0&&d->state_generation()==generation&&d->can_redo()&&!d->region_selection.active(),"outside click no-solve preserves redo and creates no history");
        d->data.layers[0].common.flags[1]=0;click(c,{4,10});check(errors==1&&!d->can_undo()&&d->can_redo(),"native target gate rejects hidden owner before selection publication");
    }
    for(int mode=0;mode<4;++mode){auto d=owner();d->set_region_selection(retas::rectangle_selection({0,0,24,12}));paintman::Canvas c(d);setup(c);c.select_wand_settings.create_type=mode;
        click(c,{25,14});check(d->region_selection.contains_document(2,6)==(mode==1||mode==2)
            &&d->region_selection.contains_document(20,6)==(mode!=2)&&d->region_selection.contains_document(25,14)==(mode==0||mode==1),"four Wand CreateType modes execute shared Boolean combine");}
    for(const auto modifier:{Qt::KeyboardModifiers(Qt::ShiftModifier),Qt::KeyboardModifiers(Qt::AltModifier),Qt::KeyboardModifiers(Qt::ShiftModifier|Qt::AltModifier)}){
        auto d=owner();d->set_region_selection(retas::rectangle_selection({0,0,24,12}));paintman::Canvas c(d);setup(c);click(c,{25,14},modifier);
        const bool subtract=modifier==Qt::AltModifier,intersect=modifier==(Qt::ShiftModifier|Qt::AltModifier);
        check(d->region_selection.contains_document(2,6)==!intersect&&d->region_selection.contains_document(20,6)==!subtract
            &&d->region_selection.contains_document(25,14)==(!subtract&&!intersect),"Wand initial modifiers override persistent combine mode");
    }
    auto d=owner();d->data.layers[0].common.x=3;d->data.layers[0].common.y=2;d->set_region_selection(retas::cleared_selection({7,4},{25,20}));paintman::Canvas c(d);setup(c);click(c,{10,10});
    check(d->region_selection.origin==std::array<int,2>{7,4}&&d->region_selection.carrier_size==std::array<int,2>{25,20}
        &&d->region_selection.contains_document(10,10)&&!d->region_selection.contains_document(21,10),"Wand maps nonzero owner and selection origins into independent carrier dimensions");
}
void parameter_kernels(){
    for(int depth:{32,64}){
        auto data=retas::make_document(6,4,depth);for(int y=0;y<4;++y)for(int x=0;x<6;++x)data.active_plane()->raster->set_pixel(x,y,retas::Pixel::rgba8(x<2?100:x<4?101:200,0,0));
        auto d=std::make_shared<retas::Document>(data);paintman::Canvas c(d);setup(c);click(c,{0,2});check(!d->region_selection.contains_document(3,2),"zero Wand margin excludes nearby different RGB");d->undo();
        c.select_wand_settings.color_margin=1;click(c,{0,2});check(d->region_selection.contains_document(3,2)&&!d->region_selection.contains_document(5,2),"Wand ColorMargin reaches actual connected mask solver");
        data=retas::make_document(15,15,depth);auto& image=*data.active_plane()->raster;const auto black=retas::Pixel::rgba8(0,0,0);
        for(int x=3;x<=11;++x){if(x!=7)image.set_pixel(x,3,black);image.set_pixel(x,11,black);}for(int y=3;y<=11;++y){image.set_pixel(3,y,black);image.set_pixel(11,y,black);}
        d=std::make_shared<retas::Document>(data);paintman::Canvas gap(d);setup(gap);click(gap,{7,7});check(d->region_selection.contains_document(0,0),"Wand open contour selects exterior without CloseGap");d->undo();
        gap.select_wand_settings.close_gap_on=1;gap.select_wand_settings.close_gap_px=3;click(gap,{7,7});check(d->region_selection.contains_document(7,7)&&!d->region_selection.contains_document(0,0),"Wand CloseGap settings route to closed-mask execution");
    }
}
void movement(){
    for(bool image:{false,true}){
        auto d=owner();d->data.layers[0].common.flags[2]=1;d->data.active_plane()->common.flags[2]=1;
        const auto green=retas::Pixel::rgba8(0,255,0);d->data.active_plane()->raster->set_pixel(6,6,green);
        auto initial=retas::rectangle_selection({4,4,8,8},{},{32,24});initial.carrier_dpi=144;d->set_region_selection(initial);paintman::Canvas c(d);setup(c);c.select_wand_settings.move_image=image;
        mouse(c,QEvent::MouseButtonPress,{6,6});check(!c.document_handoff_ready()&&d->can_undo(),"inside Replace click starts shared selection move with begin-time history");
        key(c,Qt::Key_Escape);check(!c.document_handoff_ready(),"held Wand move follows native pointer pump and ignores Escape");
        mouse(c,QEvent::MouseMove,{9,6});mouse(c,QEvent::MouseButtonRelease,{9,6});
        check(c.document_handoff_ready()&&d->region_selection.document_bounds()==retas::Rect{7,4,8,8},"Wand shared move applies pointer delta and normalizes selection state");
        check(d->has_floating_selection()==image,"MoveImage routes to actual floating image capture only when enabled");
        if(image)check(d->floating_selection()->delta==std::array<int,2>{3,0}&&d->data.active_plane()->raster->pixel(6,6).a==0,"Wand image move cuts source once and keeps non-destructive floating delta");
        else check(d->data.active_plane()->raster->pixel(6,6)==green&&!d->modified(),"selection-only move leaves artwork and file dirty unchanged");
        d->undo();check(d->region_selection==initial&&!d->has_floating_selection()&&d->data.active_plane()->raster->pixel(6,6)==green,"Wand move undo restores original source and selection");
        mouse(c,QEvent::MouseButtonPress,{6,6});c.cancel_gesture();check(c.document_handoff_ready(),"explicit settlement terminates held Wand shared move");d->undo();check(d->region_selection==initial,"settled move remains independently undoable");
    }
}
void arrow(paintman::Canvas& c,int code,QEvent::Type type=QEvent::KeyPress,Qt::KeyboardModifiers modifiers=Qt::NoModifier,bool repeat=false){
    QKeyEvent e(type,code,modifiers,QString{},repeat,1);QApplication::sendEvent(&c,&e);
}
void nudges(){
    auto initial=retas::rectangle_selection({4,4,8,8},{},{32,24});initial.carrier_dpi=144;
    auto d=owner();paintman::Canvas c(d);setup(c);int errors{};c.error=[&](QString){++errors;};
    arrow(c,Qt::Key_Right);check(!d->can_undo()&&c.document_handoff_ready(),"Wand arrow without selection does not admit history or capture");
    d->set_region_selection(initial);c.set_view_transform(2,{});
    arrow(c,Qt::Key_Right);check(!c.document_handoff_ready()&&d->region_selection.document_bounds()==retas::Rect{5,4,8,8},"arrow moves one document pixel independently of view zoom");
    arrow(c,Qt::Key_Right,QEvent::KeyRelease,Qt::NoModifier,true);
    arrow(c,Qt::Key_Right,QEvent::KeyPress,Qt::NoModifier,true);
    arrow(c,Qt::Key_Right,QEvent::KeyPress,Qt::NoModifier,true);
    arrow(c,Qt::Key_Down,QEvent::KeyPress,Qt::ShiftModifier);
    check(d->region_selection.document_bounds()==retas::Rect{7,14,8,8}&&!d->modified(),"held repeat keys share one pending group and Shift moves ten pixels");
    arrow(c,Qt::Key_Down,QEvent::KeyRelease);check(c.document_handoff_ready(),"real arrow release settles pending nudge group");
    d->undo();check(d->region_selection==initial&&!d->can_undo()&&d->can_redo(),"one undo removes complete press-repeat-release group");
    d->redo();const auto after=d->region_selection;
    arrow(c,Qt::Key_Up);arrow(c,Qt::Key_Up,QEvent::KeyRelease);d->undo();check(d->region_selection==after&&d->can_undo(),"next discrete key admits its own history after prior release");
    d->undo();
    d->set_region_selection(retas::full_selection(32,24));arrow(c,Qt::Key_Left);arrow(c,Qt::Key_Left,QEvent::KeyRelease);
    check(d->region_selection.state==retas::SelectionLayerState::Mask&&d->region_selection.mask,"release normalizes moved FullPlane backing to mask state3");d->undo();
    d->set_region_selection(initial);arrow(c,Qt::Key_Right);const auto newer=retas::rectangle_selection({20,2,2,2});d->set_region_selection(newer);arrow(c,Qt::Key_Right,QEvent::KeyRelease);
    check(d->region_selection==newer&&c.document_handoff_ready(),"stale release never normalizes or replaces newer selection");
    d=owner();paintman::Canvas failed(d);setup(failed);failed.error=[&](QString){++errors;};
    d->set_region_selection(retas::rectangle_selection({0,0,1,1},{std::numeric_limits<int>::max(),0},{32,24}));
    const auto before=d->region_selection;const auto generation=d->state_generation();const int prior_errors=errors;
    arrow(failed,Qt::Key_Right);
    check(errors==prior_errors+1&&failed.document_handoff_ready()&&d->state_generation()==generation&&!d->can_undo()&&d->region_selection==before,"overflow fails before publishing staged history or geometry");
    for(bool move_image:{false,true}){
        auto document=owner();document->set_region_selection(initial);document->data.layers[0].common.flags[2]=1;document->data.active_plane()->common.flags[2]=1;
        const auto green=retas::Pixel::rgba8(0,255,0);document->data.active_plane()->raster->set_pixel(6,6,green);
        paintman::Canvas view(document),peer(document);setup(view);setup(peer);view.select_wand_settings.move_image=move_image;
        arrow(view,Qt::Key_Right);arrow(view,Qt::Key_Right,QEvent::KeyPress,Qt::NoModifier,true);arrow(view,Qt::Key_Right,QEvent::KeyRelease);
        check(view.document_handoff_ready()&&document->has_floating_selection()==move_image&&document->region_selection.document_bounds()==retas::Rect{6,4,8,8},"nudge group routes MoveImage0/1 to shared selection or actual floating movement");
        if(move_image){
            check(document->floating_selection()->delta==std::array<int,2>{2,0}&&document->data.active_plane()->raster->pixel(6,6).a==0
                &&view.display_cache()==peer.display_cache(),"floating nudge cuts once and publishes matching shared view caches");
            view.select_wand_settings.move_image=0;arrow(view,Qt::Key_Down);arrow(view,Qt::Key_Down,QEvent::KeyRelease);
            check(document->floating_selection()->delta==std::array<int,2>{2,1},"existing floating image moves even after MoveImage option is cleared");document->undo();
            check(document->floating_selection()->delta==std::array<int,2>{2,0},"existing-floater nudge has independent offset history");
        }
        document->undo();check(document->region_selection==initial&&!document->has_floating_selection()&&document->data.active_plane()->raster->pixel(6,6)==green&&!document->can_undo(),"one nudge-group undo restores capture and all repeated offsets");
        view.changed=[] {throw std::runtime_error("nudge observer");};int notifications{};view.error=[&](QString){++notifications;};
        arrow(view,Qt::Key_Right);arrow(view,Qt::Key_Right,QEvent::KeyRelease);
        check(notifications==1&&document->can_undo()&&document->region_selection.document_bounds()==retas::Rect{5,4,8,8},"throwing terminal observer preserves committed nudge history and pixels");
    }
    for(bool resize:{false,true}){
        auto document=owner();auto full=retas::full_selection(32,24);full.carrier_dpi=144;document->set_region_selection(full);paintman::Canvas view(document);setup(view);
        arrow(view,Qt::Key_Right);
        check(document->region_selection.state==retas::SelectionLayerState::FullPlane&&document->region_selection.mask,
            "FullPlane nudge retains materialized backing until group settlement");
        if(resize)view.resize(320,280);else view.set_view_transform(2,{});
        arrow(view,Qt::Key_Right,QEvent::KeyRelease);
        check(view.document_handoff_ready()&&document->region_selection.state==retas::SelectionLayerState::Mask
            &&document->region_selection.contains_document(1,1)&&!document->region_selection.contains_document(0,1),
            "view change before release still normalizes owned FullPlane nudge without expanding coverage");
        document->undo();check(document->region_selection==full&&!document->can_undo(),"view-change settlement keeps the original single nudge history");
    }
    auto full_lifetime=owner();full_lifetime->set_region_selection(retas::full_selection(32,24));
    auto* full_view=new paintman::Canvas(full_lifetime);setup(*full_view);arrow(*full_view,Qt::Key_Right);delete full_view;
    check(full_lifetime->region_selection.state==retas::SelectionLayerState::Mask&&full_lifetime->region_selection.mask
        &&full_lifetime->region_selection.contains_document(1,1)&&!full_lifetime->region_selection.contains_document(0,1),
        "Canvas destruction normalizes pending FullPlane backing to precise mask coverage");
    full_lifetime->undo();check(full_lifetime->region_selection.state==retas::SelectionLayerState::FullPlane&&!full_lifetime->can_undo(),
        "destructor settlement preserves one undoable original selection");
    auto lifetime=owner();lifetime->set_region_selection(initial);auto* view=new paintman::Canvas(lifetime);setup(*view);QPointer<paintman::Canvas> alive(view);view->changed=[view]{delete view;};arrow(*view,Qt::Key_Right);
    check(!alive&&lifetime->can_undo()&&lifetime->region_selection.document_bounds()==retas::Rect{5,4,8,8},"synchronous view destruction settles owned nudge without reverting publication");
}
void provider_and_production(const QString& path){
    paintman::SelectWandOptions provider;check(provider.settings()==retas::SelectWandSettings{},"Wand provider loads native defaults");
    provider.set_metric(true);check(provider.settings().close_gap_mm==0.5,"metric editor range does not overwrite provider default .5mm");provider.set_metric(false);
    for(int mode:{1,2,0}){provider.execute_option(2503);check(provider.settings().create_type==mode,"Wand local CreateType shortcut preserves native three-state cycle");}
    check(provider.option_state(2511)==1&&provider.option_state(2517)==1&&provider.option_state(2502)==2,"Wand option dispatch exposes only native commands");
    provider.execute_option(2511);provider.execute_option(2517);auto s=provider.settings();s.color_margin=17;provider.set_settings(s);paintman::SelectWandOptions loaded;
    check(loaded.settings()==provider.settings(),"Wand persistent provider round-trips gap/margin/move settings");provider.set_settings({});
    paintman::MainWindow w;w.show();w.open_file(path);drain();auto* c=w.active_canvas();check(c,"production Wand fixture opens");c->set_view_transform(1,{});c->setFocus();key(*c,Qt::Key_W,"w");
    check(c->tool=="SLWD","native W shortcut activates actual Wand controller");
    auto* options=dynamic_cast<paintman::SelectWandOptions*>(w.findChild<QWidget*>("select-wand-options"));check(options&&w.findChild<QTabWidget*>("tool-options-tabs")->currentWidget()==options,"Wand has dedicated production options tab");
    command(w,"SHORTCUT_TOOLOPTION_CHANGE_SELECT");check(c->select_wand_settings.create_type==1,"public CreateType reaches live Canvas provider");
    command(w,"SHORTCUT_TOOLOPTION_TOGGLE_CLOSEGAPON");check(c->select_wand_settings.close_gap_on,"public CloseGap reaches live Canvas provider");
    auto* margin=w.findChild<QSpinBox*>("select-wand-margin");check(margin,"production margin editor exists");margin->setValue(9);check(c->select_wand_settings.color_margin==9,"actual margin editor updates Wand execution settings");
    options->set_settings({});options->changed();click(*c,{4,10});check(c->document->can_undo()&&c->document->region_selection.contains_document(4,10),"production Wand click publishes actual mask");
    command(w,"EDIT_UNDO");check(!c->document->region_selection.active(),"production Undo restores cleared selection");
}
}
int main(int argc,char** argv){QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);app.setOrganizationName("PaintManWandContracts");app.setApplicationName("Ui");QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{click_and_combine();parameter_kernels();movement();nudges();const auto path=temp.filePath("wand.cel");retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(owner()->data));provider_and_production(path);
        std::cout<<checks<<" Wand UI checks passed\n";return 0;}catch(const std::exception& e){std::cerr<<"after "<<checks<<" checks: "<<e.what()<<'\n';return 1;}}
