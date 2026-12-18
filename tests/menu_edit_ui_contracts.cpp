#include "main_window.hpp"
#include "panels/color_palette.hpp"
#include "platform_paths.hpp"
#include "retas/tga.hpp"
#include "retas/fill.hpp"
#include <QAction>
#include <QApplication>
#include <QMouseEvent>
#include <QMessageBox>
#include <QPointer>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
QAction* command(paintman::MainWindow& window,const char* id){
    auto* action=window.findChild<QAction*>(id);check(action,"menu action is registered");return action;
}
void mouse(paintman::Canvas& canvas,QEvent::Type type,QPointF point){
    point=canvas.document_to_viewport().map(point);
    QMouseEvent event(type,point,point,point,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(&canvas,&event);
}
struct Fixture {
    QPointer<paintman::MainWindow> window;
    QPointer<paintman::Canvas> canvas;
    std::shared_ptr<retas::Document> owner;
    retas::DocumentData baseline;
    std::uint64_t generation{};
    explicit Fixture(const QString& path,bool live_spread=false,bool private_eraser=false){
        window=new paintman::MainWindow;window->show();window->open_file(path);drain();
        canvas=window->active_canvas();check(canvas,"menu fixture opens a Canvas");owner=canvas->document;
        owner->data.layers[0].common.x=2;owner->data.layers[0].common.y=1;
        owner->data.active_plane()->common.x=9;owner->data.active_plane()->common.y=7;
        auto sibling=owner->data.layers[0].planes[0];sibling.raster=retas::Raster(16,12);
        sibling.raster->set_pixel(1,1,retas::Pixel::rgba8(90,80,70));owner->data.layers[0].planes.push_back(sibling);
        if(live_spread){
            auto& raster=*owner->data.active_plane()->raster;const auto green=retas::Pixel::rgba8(0,180,0);
            raster.set_pixel(2,4,green);raster.set_pixel(6,3,green);raster.set_pixel(6,5,green);
        }
        if(private_eraser){
            // This is a current-target menu fixture, not a multi-plane ERAS operation.
            owner->data.layers[0].planes[0].common.flags[2]=1;
            owner->data.layers[0].planes[1].common.flags[2]=0;
            retas::fill_rectangle(*owner->data.active_plane()->raster,{3,4,4,3},retas::Pixel::rgba8(40,80,120));
        }
        owner->transact("redo sentinel",[](auto& data){data.active_plane()->raster->set_pixel(0,0,retas::Pixel::rgba8(5,6,7));});owner->undo();
        baseline=owner->data;generation=owner->state_generation();
        canvas->error=[](QString){};canvas->refresh();canvas->set_view_transform(1,{});
        canvas->tool=live_spread?"SPFL":private_eraser?"ERAS":"BRSH";
        canvas->fill_settings.use_mm_for_tools=0;canvas->fill_settings.spread_fill.pen_width_px=1;
        canvas->fill_settings.spread_fill.effect_choice=2;canvas->fill_settings.undo_time_seconds=60;canvas->pressure_enabled=false;canvas->options.radius=1;
        canvas->brush_tool_settings.width_px=2;canvas->brush_tool_settings.pressure_on=false;canvas->options.color=retas::Pixel::rgba8(230,30,40);
    }
    ~Fixture(){if(window)delete window.data();drain();}
    void begin_live_spread(bool expect_active=true){
        canvas->set_selection({});mouse(*canvas,QEvent::MouseButtonPress,{4,5});mouse(*canvas,QEvent::MouseMove,{12,5});
        check((!expect_active||!canvas->document_handoff_ready())&&!owner->data.active_plane()->raster->same_pixels(*baseline.active_plane()->raster),
              "menu fixture has a real uncommitted live Spread Fill edit");
        canvas->set_selection(retas::Rect{3,2,1,1});
    }
};
enum class Reentry {DeleteHost,DeleteWindow,Rebind,Commit,NewGesture,Selection,Plane};
void cancelled_entry(const QString& path,const char* id,Reentry reentry){
    Fixture f(path,true);f.begin_live_spread();const auto original=f.owner;
    auto replacement=std::make_shared<retas::Document>(retas::make_document(16,12));
    QMdiSubWindow* host{};for(auto* parent=f.canvas->parentWidget();parent;parent=parent->parentWidget())
        if(auto* candidate=dynamic_cast<QMdiSubWindow*>(parent)){host=candidate;break;}
    check(host,"menu fixture has a view host");
    bool called{};f.canvas->changed={};
    f.canvas->pixels_changed=[&](QRect){
        called=true;if(f.canvas)f.canvas->pixels_changed={};
        switch(reentry){
        case Reentry::DeleteHost:delete host;break;
        case Reentry::DeleteWindow:delete f.window.data();break;
        case Reentry::Rebind:f.canvas->document=replacement;break;
        case Reentry::Commit:original->transact("callback edit",[](auto& data){data.active_plane()->raster->set_pixel(10,8,retas::Pixel::rgba8(1,2,3));});break;
        case Reentry::NewGesture:f.canvas->set_selection({});mouse(*f.canvas,QEvent::MouseButtonPress,{4,5});mouse(*f.canvas,QEvent::MouseMove,{12,5});break;
        case Reentry::Selection:f.canvas->set_selection(retas::Rect{7,2,1,1});break;
        case Reentry::Plane:original->data.layers[0].current_plane=1;break;
        }
    };
    command(*f.window,id)->trigger();
    check(called,"menu entry cancels the old live Spread Fill and invokes its notification");
    check(original->data.layers[0].planes[0].raster->pixel(1,1)==f.baseline.layers[0].planes[0].raster->pixel(1,1),
          "aborted menu never writes its selected pixel after cancellation reentry");
    if(reentry==Reentry::Commit){
        check(original->state_generation()==f.generation+1&&original->can_undo()
              &&original->data.active_plane()->raster->pixel(10,8)==retas::Pixel::rgba8(1,2,3),
              "callback commit is retained without an extra outer menu transaction");
    }else{
        check(original->state_generation()==f.generation&&!original->can_undo()&&original->can_redo(),
              "aborted menu preserves the original clean revision and redo tail");
    }
    if(reentry==Reentry::NewGesture){
        check(f.canvas&&!f.canvas->document_handoff_ready(),"callback-created gesture stays active after the outer menu aborts");
        f.canvas->cancel_gesture();
        check(original->data.layers[0].planes[0].raster->same_pixels(*f.baseline.layers[0].planes[0].raster),"replacement cancellation restores the complete original baseline");
    }
    if(reentry!=Reentry::Commit)check(original->data.layers[0].planes[0].raster->same_pixels(*f.baseline.layers[0].planes[0].raster),
        "aborted menu retains the full original plane baseline");
    if(reentry==Reentry::Rebind)check(!replacement->can_undo()&&!replacement->modified(),"menu never edits a rebound document");
    if(reentry==Reentry::DeleteHost||reentry==Reentry::DeleteWindow)check(!f.canvas,"synchronous view destruction is safe at menu entry");
}
void stale_live_spread(const QString& path,int finish_mode){
    Fixture f(path,true);bool committed{};f.canvas->changed={};
    retas::DocumentData newer;std::uint64_t generation{};
    f.canvas->pixels_changed=[&](QRect){
        if(committed)return;
        check(!f.owner->data.active_plane()->raster->same_pixels(*f.baseline.active_plane()->raster),
            "Spread callback observes the genuine live write before revising the document");
        committed=true;
        f.owner->transact("live callback edit",[](auto& data){data.active_plane()->raster->set_pixel(10,8,retas::Pixel::rgba8(9,8,7));});
        newer=f.owner->data;generation=f.owner->state_generation();
    };
    f.canvas->set_selection({});mouse(*f.canvas,QEvent::MouseButtonPress,{4,5});mouse(*f.canvas,QEvent::MouseMove,{12,5});
    check(committed&&generation==f.generation+1,"live paint notification creates a newer document revision");
    // SPFL rejects its stale baseline synchronously after the callback. A
    // subsequent menu action is a separate legitimate edit on the new state.
    check(f.canvas->document_handoff_ready()&&f.owner->state_generation()==generation
        &&f.owner->data.active_plane()->raster->same_pixels(*newer.active_plane()->raster),
        "Spread move discards its stale gesture without overwriting the callback revision");
    if(finish_mode==0){
        f.canvas->set_selection(retas::Rect{3,2,1,1});command(*f.window,"EDIT_FILL")->trigger();
        check(f.owner->state_generation()==generation+1&&f.owner->can_undo(),
            "a later legitimate menu edit creates only its own history item");
        f.owner->undo();
        check(f.owner->data.active_plane()->raster->same_pixels(*newer.active_plane()->raster),
            "menu Undo restores the callback's complete snapshot without a stale Spread history item");
    }else{
        if(finish_mode==1)mouse(*f.canvas,QEvent::MouseButtonRelease,{12,5});
        else delete f.window.data();
        check(f.owner->state_generation()==generation&&f.owner->data.active_plane()->raster->same_pixels(*newer.active_plane()->raster),
            "pointer release and view destruction never restore or commit a stale Spread baseline");
    }
}

void pending_spread(const QString& path,bool callback_commit){
    Fixture f(path);auto& raster=*f.owner->data.active_plane()->raster;
    const auto green=retas::Pixel::rgba8(0,180,0);raster.set_pixel(2,4,green);raster.set_pixel(6,3,green);raster.set_pixel(6,5,green);
    const auto before=*f.owner->data.active_plane()->raster;
    f.canvas->refresh();f.canvas->tool="SPFL";f.canvas->fill_settings.use_mm_for_tools=0;
    f.canvas->fill_settings.spread_fill.pen_width_px=1;f.canvas->fill_settings.spread_fill.effect_choice=2;f.canvas->fill_settings.undo_time_seconds=60;
    mouse(*f.canvas,QEvent::MouseButtonPress,{4,5});mouse(*f.canvas,QEvent::MouseMove,{12,5});mouse(*f.canvas,QEvent::MouseButtonRelease,{12,5});
    check(!f.canvas->document_handoff_ready()&&raster.pixel(6,4)==green&&f.owner->state_generation()==f.generation,
          "released Spread Fill remains pending before the menu settles it");
    f.canvas->set_selection(retas::Rect{3,2,1,1});
    if(callback_commit)f.canvas->pixels_changed=[&](QRect){f.canvas->pixels_changed={};f.owner->transact("spread notification edit",[](auto& data){data.active_plane()->raster->set_pixel(10,8,retas::Pixel::rgba8(1,2,3));});};
    command(*f.window,"EDIT_CLEAR")->trigger();
    check(f.owner->state_generation()==f.generation+2,"Spread settlement admits its own commit but counts callback edits separately");
    if(callback_commit)check(f.owner->data.active_plane()->raster->pixel(1,1)==before.pixel(1,1)
        &&f.owner->data.active_plane()->raster->pixel(10,8)==retas::Pixel::rgba8(1,2,3),"callback revision after a valid SPFL flush aborts the outer menu");
    else{
        check(!f.owner->data.active_plane()->raster->pixel(1,1).a,"a valid SPFL flush lets the original menu operation continue");
        f.owner->undo();check(f.owner->data.active_plane()->raster->pixel(1,1)==before.pixel(1,1)&&f.owner->data.active_plane()->raster->pixel(6,4)==green,
              "one undo removes only the menu edit, preserving the settled Spread stroke");
    }
}
void rebound_peer(const QString& path,bool old_owner_active){
    Fixture f(path,true);command(*f.window,"WINDOW_NEWCELWINDOW")->trigger();drain();
    const QPointer<paintman::Canvas> peer(f.window->active_canvas());
    check(peer&&peer!=f.canvas&&peer->document==f.owner,"rebind fixture has two views of the original document");
    if(!old_owner_active){
        QMdiSubWindow* host{};for(auto* parent=f.canvas->parentWidget();parent;parent=parent->parentWidget())
            if(auto* candidate=dynamic_cast<QMdiSubWindow*>(parent)){host=candidate;break;}
        check(host,"rebound active view has a selectable host");f.window->findChild<QMdiArea*>()->setActiveSubWindow(host);
    }
    f.canvas->setFocus();drain();
    auto replacement=std::make_shared<retas::Document>(retas::make_document(16,12));
    const auto original_notify=f.canvas->pixels_changed;f.canvas->changed={};
    f.canvas->pixels_changed=[&](QRect damage){original_notify(damage);};
    f.begin_live_spread();
    // Rebind after the live move. A rebind inside the SPFL callback would be
    // detected and cancelled synchronously before the menu can see it.
    f.canvas->document=replacement;
    check(f.canvas->document==replacement&&f.canvas->gesture_document()==f.owner,
          "a rebound live view retains the document that owns its Spread Fill baseline");
    if(old_owner_active){peer->setFocus();drain();}
    check(f.window->active_canvas()==(old_owner_active?peer:f.canvas)&&!f.canvas->document_handoff_ready(),
          "either active owner sees the rebound view's unsettled Spread Fill");
    peer->set_selection(retas::Rect{3,2,1,1});command(*f.window,"EDIT_FILL")->trigger();
    check(f.owner->state_generation()==f.generation&&f.owner->data.layers[0].planes[0].raster->same_pixels(*f.baseline.layers[0].planes[0].raster)
          &&f.canvas->document_handoff_ready()&&!replacement->can_undo(),
          "old-owner menu rolls back the rebound peer and aborts without merging its uncommitted pixels");
    const auto expected=f.baseline.composite_pixel(8,5);const auto displayed=peer->display_cache().pixel(8,5);
    check(qRed(displayed)==expected.r/257&&qGreen(displayed)==expected.g/257&&qBlue(displayed)==expected.b/257&&qAlpha(displayed)==expected.a/257,
          "old-owner views restore exact baseline pixels after the peer's Spread Fill settlement aborts");
}
void private_brush_menu(const QString& path,bool clear,bool eraser=false){
    Fixture f(path,false,eraser);f.canvas->set_selection({});
    paintman::ColorPalette* palette{};
    for(auto* widget:f.window->findChildren<QWidget*>())if(auto* found=dynamic_cast<paintman::ColorPalette*>(widget)){palette=found;break;}
    check(palette&&bool(palette->current_color_changed),"menu fixture exposes foreground color service");
    const auto fill_color=retas::Pixel::rgba8(230,30,40);
    palette->set_current_color(fill_color);palette->current_color_changed(fill_color);
    mouse(*f.canvas,QEvent::MouseButtonPress,{6,6});mouse(*f.canvas,QEvent::MouseMove,{7,6});
    check(!f.canvas->document_handoff_ready()&&f.owner->data.active_plane()->raster->same_pixels(*f.baseline.active_plane()->raster)
        &&(eraser?qAlpha(f.canvas->display_cache().pixel(6,6))==0:qAlpha(f.canvas->display_cache().pixel(6,6))!=0)&&!f.owner->can_undo()&&f.owner->can_redo(),
        "Private raster menu fixture has private preview pixels while the shared baseline and redo remain untouched");
    f.canvas->set_selection(retas::Rect{3,2,1,1});command(*f.window,clear?"EDIT_CLEAR":"EDIT_FILL")->trigger();
    const auto& raster=*f.owner->data.active_plane()->raster;
    check(f.canvas->document_handoff_ready()&&f.owner->state_generation()==f.generation+1&&f.owner->can_undo()
        &&!f.owner->can_redo()&&raster.pixel(4,5)==f.baseline.active_plane()->raster->pixel(4,5)
        &&qAlpha(f.canvas->display_cache().pixel(6,6))==f.baseline.active_plane()->raster->pixel(4,5).a/257,
        "menu cancels private raster stroke scratch before publishing exactly one selected-pixel edit");
    check(clear?!raster.pixel(1,1).a:raster.pixel(1,1)==fill_color,"menu edits the requested selected pixel after private scratch cancellation");
    f.owner->undo();check(f.owner->data.active_plane()->raster->same_pixels(*f.baseline.active_plane()->raster)
        &&!f.owner->can_undo()&&f.owner->can_redo(),"one menu Undo restores the exact baseline without a hidden raster stroke history item");
}
void invert_selection(const QString& path,int depth,retas::SelectionLayerState state,bool empty=false){
    Fixture f(path);auto data=retas::make_document(16,12,depth);
    auto& layer=data.layers[0];layer.common.x=2;layer.common.y=1;
    auto& plane=*data.active_plane();plane.common.x=9;plane.common.y=7;
    const auto color=depth==64?retas::Pixel{12345,23456,34567,45678}:retas::Pixel::rgba8(20,80,140,180);
    retas::fill_rectangle(*plane.raster,{0,0,16,12},color);
    plane.pixels_changed=false;
    auto sibling=plane;sibling.common.flags[1]=0;layer.planes.push_back(sibling);
    const auto history_limit=f.canvas->document->history_limit();f.owner=std::make_shared<retas::Document>(std::move(data));f.owner->set_history_limit(history_limit);f.canvas->document=f.owner;
    // Carrier and raster have different nonzero origins: (x,y) -> (x-1,y+1).
    auto mask=std::make_shared<retas::BinaryMask>(16,12);
    if(!empty)for(int y=2;y<7;++y)for(int x=3;x<8;++x)
        if((x!=5||y!=4)&&(x!=7||y!=6))mask->set(x,y);
    retas::RegionSelection selection{state,{3,2,5,5},{1,2},mask,{16,12}};
    if(state==retas::SelectionLayerState::Rectangle)selection.mask.reset();
    if(state==retas::SelectionLayerState::Cleared)selection=retas::cleared_selection();
    f.owner->set_region_selection(selection);
    f.owner->transact("redo sentinel",[](auto& d){d.active_plane()->raster->set_pixel(0,0,{});});f.owner->undo();
    const auto before=f.owner->data;const auto generation=f.owner->state_generation();
    f.canvas->refresh();
    command(*f.window,"WINDOW_NEWCELWINDOW")->trigger();drain();
    auto* peer=f.window->active_canvas();check(peer&&peer!=f.canvas&&peer->document==f.owner,"Invert fixture has shared document views");
    command(*f.window,"INVERT")->trigger();
    const retas::Pixel inverse{std::uint16_t(65535-color.r),std::uint16_t(65535-color.g),std::uint16_t(65535-color.b),color.a};
    for(int y=0;y<12;++y)for(int x=0;x<16;++x){
        const bool in_bounds=x>=2&&x<7&&y>=3&&y<8;
        const bool selected=state==retas::SelectionLayerState::Cleared
            ||(in_bounds&&(state==retas::SelectionLayerState::Rectangle||(!empty&&(x!=4||y!=5)&&(x!=6||y!=7))));
        check(f.owner->data.active_plane()->raster->pixel(x,y)==(selected?inverse:color),
            "Invert changes exact RGB at selected bits, preserves alpha, holes and outer corners");
    }
    check(f.owner->data.layers[0].planes[1].raster->same_pixels(*before.layers[0].planes[1].raster),"Invert leaves sibling planes unchanged");
    check(f.owner->region_selection==selection,"Invert preserves selection carrier, mask and state");
    const auto expected=retas::PreviewScene(f.owner->data).render({4,4,1,1}).pixel(4,4);
    check(f.canvas->display_cache().pixel(4,4)==qRgba(expected.r,expected.g,expected.b,expected.a)
        &&f.canvas->display_cache()==peer->display_cache(),
        "Invert refreshes the sibling view composite cache");
    if(empty){
        check(f.owner->state_generation()==generation&&!f.owner->modified()&&!f.owner->can_undo()&&f.owner->can_redo()
            &&f.owner->data.active_plane()->pixels_changed==before.active_plane()->pixels_changed,
            "zero-bit Invert preserves clean state, edit marker and redo without history");
        return;
    }
    check(f.owner->state_generation()==generation+1&&f.owner->modified()&&f.owner->can_undo()&&!f.owner->can_redo()
        &&f.owner->data.active_plane()->pixels_changed,"Invert publishes exactly one dirty transaction");
    const auto after=*f.owner->data.active_plane()->raster;
    command(*f.window,"EDIT_UNDO")->trigger();
    check(!f.owner->modified()&&!f.owner->can_undo()&&f.owner->can_redo()
        &&f.owner->data.active_plane()->raster->same_pixels(*before.active_plane()->raster)&&f.owner->region_selection==selection,
        "Invert Undo restores all original channels and preserves the runtime selection");
    command(*f.window,"EDIT_REDO")->trigger();
    check(f.owner->modified()&&f.owner->data.active_plane()->raster->same_pixels(after)&&f.owner->region_selection==selection,
        "Invert Redo restores exact pixels and preserves the runtime selection");
}
void invert_mixed_dpi(const QString& path,bool layer_dpi){
    Fixture f(path);f.canvas->set_selection(retas::Rect{3,2,1,1});
    if(layer_dpi)f.owner->data.layers[0].common.resolution*=2;
    else f.owner->data.active_plane()->raster->resolution*=2;
    const auto before=f.owner->data;const auto generation=f.owner->state_generation();
    bool rejected{};
    QTimer::singleShot(0,[&]{for(auto* top:QApplication::topLevelWidgets())if(auto* box=qobject_cast<QMessageBox*>(top)){
        rejected=box->text().contains("不同分辨率");box->accept();
    }});
    command(*f.window,"INVERT")->trigger();
    check(rejected&&f.owner->state_generation()==generation&&!f.owner->modified()&&!f.owner->can_undo()&&f.owner->can_redo()
        &&f.owner->data.active_plane()->raster->same_pixels(*before.active_plane()->raster)
        &&f.owner->data.active_plane()->pixels_changed==before.active_plane()->pixels_changed,
        "Invert rejects mixed owner/raster DPI without pixels, markers, dirty or history publication");
}
}
int main(int argc,char** argv){
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);
    app.setOrganizationName("PaintManContractTests");app.setApplicationName("MenuEditUi");QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir temp;if(!temp.isValid())return 1;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{
        retas::Raster source(16,12);source.set_pixel(1,1,retas::Pixel::rgba8(20,30,40));
        const auto path=temp.filePath("menu.tga");retas::write_file_atomic(paintman::native_path(path),retas::encode_tga(source,{false,32}));
        for(int depth:{32,64}){
            for(auto state:{retas::SelectionLayerState::Mask,retas::SelectionLayerState::VectorIndicated,
                retas::SelectionLayerState::Rectangle,retas::SelectionLayerState::Cleared})invert_selection(path,depth,state);
            invert_selection(path,depth,retas::SelectionLayerState::Mask,true);
        }
        invert_mixed_dpi(path,false);invert_mixed_dpi(path,true);
        for(const auto* id:{"EDIT_FILL","EDIT_CHANGEGRAY","INVERT"})for(const auto reentry:{Reentry::DeleteHost,Reentry::DeleteWindow,Reentry::Rebind,Reentry::Commit,Reentry::NewGesture})cancelled_entry(path,id,reentry);
        cancelled_entry(path,"INVERT",Reentry::Selection);cancelled_entry(path,"INVERT",Reentry::Plane);
        cancelled_entry(path,"EDIT_CHANGEGRAY",Reentry::Selection);cancelled_entry(path,"EDIT_CHANGEGRAY",Reentry::Plane);
        cancelled_entry(path,"MIRROR_H",Reentry::DeleteHost);
        for(int mode=0;mode<3;++mode)stale_live_spread(path,mode);
        pending_spread(path,false);pending_spread(path,true);rebound_peer(path,true);rebound_peer(path,false);
        private_brush_menu(path,false);private_brush_menu(path,true);
        private_brush_menu(path,false,true);private_brush_menu(path,true,true);
        std::cout<<checks<<" menu edit UI checks passed\n";return 0;
    }catch(const std::exception& error){std::cerr<<"after "<<checks<<" checks: "<<error.what()<<'\n';return 1;}
}
