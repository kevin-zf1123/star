#include "canvas/canvas.hpp"
#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
void mouse(paintman::Canvas& canvas,QEvent::Type type,QPointF document,Qt::KeyboardModifiers mods=Qt::NoModifier,Qt::MouseButton button=Qt::LeftButton){
    const auto p=canvas.document_to_viewport().map(document);
    QMouseEvent event(type,p,p,p,type==QEvent::MouseMove?Qt::NoButton:button,type==QEvent::MouseButtonRelease?Qt::NoButton:button,mods);
    QApplication::sendEvent(&canvas,&event);
}
void click(paintman::Canvas& c,QPointF p){mouse(c,QEvent::MouseButtonPress,p);mouse(c,QEvent::MouseButtonRelease,p);}
void key(paintman::Canvas& c,int key,Qt::KeyboardModifiers mods=Qt::NoModifier){QKeyEvent event(QEvent::KeyPress,key,mods);QApplication::sendEvent(&c,&event);}
struct Fixture {
    std::shared_ptr<retas::Document> owner;
    paintman::Canvas canvas;
    retas::Pixel green=retas::Pixel::rgba8(0,255,0),red=retas::Pixel::rgba8(201,21,43),blue=retas::Pixel::rgba8(31,61,211);
    int errors{};
    explicit Fixture(int mode,int depth=32):owner(std::make_shared<retas::Document>(retas::make_document(96,96,depth))),canvas(owner){
        auto& r=*owner->data.active_plane()->raster;
        for(int x:{20,60})for(int i=0;i<=10;++i){r.set_pixel(x+i,20,green);r.set_pixel(x+i,30,green);r.set_pixel(x,20+i,green);r.set_pixel(x+10,20+i,green);}
        canvas.resize(320,320);canvas.set_view_transform(1,{});canvas.tool="CLFL";canvas.options.color=red;
        canvas.fill_settings.close_fill.pen_type=mode;canvas.fill_settings.close_fill.only_transparent=1;
        canvas.error=[this](QString){++errors;};
    }
    retas::Pixel pixel(int x,int y)const{return owner->data.active_plane()->raster->pixel(x,y);}
    void points(std::initializer_list<QPointF> points){for(auto p:points)click(canvas,p);}
    void first_box(){points({{10,10},{40,10},{40,40},{10,40}});}
    void lasso(std::initializer_list<QPointF> points){auto it=points.begin();mouse(canvas,QEvent::MouseButtonPress,*it++);for(;it!=points.end();++it)mouse(canvas,QEvent::MouseMove,*it);mouse(canvas,QEvent::MouseButtonRelease,*(points.end()-1));}
    void seed_redo(){owner->transact("sentinel",[&](retas::DocumentData& d){d.active_plane()->raster->set_pixel(0,0,blue);});owner->undo();canvas.refresh();}
};
void geometry_and_history(){
    Fixture rectangle(1);mouse(rectangle.canvas,QEvent::MouseButtonPress,{20,20});mouse(rectangle.canvas,QEvent::MouseButtonRelease,{30,30});
    check(!rectangle.owner->can_undo()&&rectangle.pixel(25,25).a==0,"half-open rectangle omits right/bottom boundary and rejects the touching inner component");
    mouse(rectangle.canvas,QEvent::MouseButtonPress,{20,20});mouse(rectangle.canvas,QEvent::MouseButtonRelease,{31,31});
    check(rectangle.pixel(25,25)==rectangle.red&&rectangle.pixel(20,25)==rectangle.green,"extending rectangle past the complete boundary permits enclosed Close fill");
    for(int depth:{32,64})for(int mode:{2,3}){
        Fixture f(mode,depth);
        if(mode==2){f.first_box();check(!f.owner->modified()&&!f.owner->can_undo()&&f.pixel(25,25).a==0&&!f.canvas.document_handoff_ready(),"polygon clicks only retain a preview");key(f.canvas,Qt::Key_Return);}
        else f.lasso({{10,10},{40,10},{40,40},{10,40},{10,10}});
        check(f.errors==0&&f.pixel(25,25)==f.red&&f.pixel(20,25)==f.green&&f.pixel(65,25).a==0&&f.pixel(5,5).a==0,"Close polygon fills enclosed component and preserves boundary, exterior and other box");
        check(f.owner->state_generation()==1&&f.owner->can_undo()&&f.canvas.document_handoff_ready(),"completed Close range creates one transaction and ends capture");
        f.owner->undo();check(f.pixel(25,25).a==0&&!f.owner->can_undo()&&f.owner->can_redo(),"Close polygon undo restores source and retains exactly one redo");
        f.owner->redo();check(f.pixel(25,25)==f.red,"Close polygon redo restores fill");
    }
    Fixture triangle(2);triangle.points({{10,10},{80,10},{10,80}});key(triangle.canvas,Qt::Key_Return);
    check(triangle.pixel(25,25)==triangle.red&&triangle.pixel(65,25).a==0,"triangular request does not fill a box crossing its diagonal even within the bounding rectangle");
    Fixture double_click(2);double_click.first_box();mouse(double_click.canvas,QEvent::MouseButtonDblClick,{80,80});
    check(double_click.pixel(25,25)==double_click.red&&double_click.pixel(65,25).a==0&&double_click.canvas.document_handoff_ready(),"double click finalizes stored points without adding the click location");
    for(double zoom:{0.5,2.0}){
        Fixture near(2);near.canvas.set_view_transform(zoom,{});near.first_box();click(near.canvas,{10+3/zoom,10});
        check(near.pixel(25,25)==near.red&&near.canvas.document_handoff_ready(),"returning within eight viewport pixels closes the Close polygon at either zoom");
    }
    Fixture offset(3,64);offset.owner->data.layers[0].common.x=8;offset.owner->data.active_plane()->common.x=7;offset.canvas.refresh();
    offset.canvas.set_selection(retas::Rect{30,15,25,25});offset.lasso({{25,10},{95,10},{95,40},{25,40},{25,10}});
    check(offset.errors==0&&!offset.owner->can_undo()&&offset.pixel(25,25).a==0,"selection cleanup cutting through an enclosed component exposes its boundary and prevents partial Close fill");
    offset.canvas.set_selection(retas::Rect{27,15,15,25});offset.lasso({{25,10},{95,10},{95,40},{25,40},{25,10}});
    check(offset.pixel(25,25)==offset.red&&offset.pixel(21,25)==offset.red&&offset.pixel(65,25).a==0,"complete selection uses owner origin for the Close mask and ignores stored plane position");
}
void cancellation_and_changes(){
    Fixture cancel(2);cancel.seed_redo();const auto generation=cancel.owner->state_generation();cancel.first_box();
    key(cancel.canvas,Qt::Key_Escape);check(!cancel.canvas.document_handoff_ready()&&!cancel.owner->can_undo(),"Escape removes one vertex while keeping remaining preview");
    mouse(cancel.canvas,QEvent::MouseButtonPress,{80,80},Qt::NoModifier,Qt::RightButton);
    mouse(cancel.canvas,QEvent::MouseButtonRelease,{80,80},Qt::NoModifier,Qt::RightButton);
    key(cancel.canvas,Qt::Key_Return);
    check(cancel.canvas.document_handoff_ready()&&cancel.pixel(25,25).a==0&&cancel.owner->can_redo()&&cancel.owner->state_generation()==generation,"insufficient ring ends without pixels, dirty, history or redo loss");
    Fixture mode(2);mode.first_box();auto settings=mode.canvas.fill_settings;settings.close_fill.pen_type=3;mode.canvas.set_fill_settings(settings);
    check(!mode.canvas.document_handoff_ready()&&!mode.owner->can_undo(),"Close polygon to lasso retains the existing ring");
    mouse(mode.canvas,QEvent::MouseButtonRelease,{10,10});check(mode.pixel(25,25)==mode.red&&mode.canvas.document_handoff_ready(),"release after switching to lasso finalizes retained points");
    Fixture mode_cancel(2);mode_cancel.seed_redo();mode_cancel.first_box();settings=mode_cancel.canvas.fill_settings;settings.close_fill.pen_type=1;mode_cancel.canvas.set_fill_settings(settings);
    check(mode_cancel.canvas.document_handoff_ready()&&mode_cancel.owner->can_redo()&&!mode_cancel.owner->can_undo(),"switching from Close polygon to rectangle cancels without losing redo");
    Fixture stale(2);stale.first_box();stale.owner->transact("external",[&](retas::DocumentData& d){d.active_plane()->raster->set_pixel(1,1,stale.blue);});key(stale.canvas,Qt::Key_Return);
    check(stale.errors==1&&stale.pixel(1,1)==stale.blue&&stale.pixel(25,25).a==0&&stale.owner->state_generation()==1&&stale.canvas.document_handoff_ready(),"external commit rejects stale Close range without rolling back external pixels");
    Fixture selection(2);selection.first_box();selection.canvas.set_selection(retas::Rect{0,0,48,48});key(selection.canvas,Qt::Key_Return);
    check(selection.errors==1&&!selection.owner->can_undo()&&selection.canvas.document_handoff_ready(),"selection drift cancels stored Close geometry");
    Fixture target(2);target.first_box();target.owner->data.layers[0].planes.push_back(*target.owner->data.active_plane());target.owner->data.layers[0].current_plane=1;key(target.canvas,Qt::Key_Return);
    check(target.errors==1&&!target.owner->can_undo()&&target.pixel(25,25).a==0,"current-plane drift without a history change rejects old Close output");
    Fixture view(2);view.first_box();view.canvas.set_view_transform(2,{});key(view.canvas,Qt::Key_Return);
    check(view.errors==1&&!view.owner->can_undo()&&view.canvas.document_handoff_ready(),"viewport change rejects captured Close points");
    Fixture sibling(2);sibling.first_box();paintman::Canvas other(sibling.owner);other.resize(320,320);other.set_view_transform(1,{});other.tool="LCOL";other.line_color_settings.pen_type=1;other.options.color=sibling.blue;
    mouse(other,QEvent::MouseButtonPress,{60,20});mouse(other,QEvent::MouseButtonRelease,{71,31});
    check(sibling.canvas.document_handoff_ready()&&sibling.pixel(25,25).a==0&&sibling.pixel(60,25)==sibling.blue&&sibling.owner->state_generation()==1,"another view cancels Close preview before committing its own operation");
}
void live_options_and_notifications(){
    for(int mode:{0,1,2,3}){
        Fixture live(mode);live.canvas.fill_settings.close_fill.pen_width_px=60;
        mouse(live.canvas,QEvent::MouseButtonPress,mode==0?QPointF(25,25):QPointF(10,10));
        if(mode>=2){mouse(live.canvas,QEvent::MouseButtonRelease,{10,10});if(mode==3){ // Start a fresh lasso after the intentionally insufficient first release.
            mouse(live.canvas,QEvent::MouseButtonPress,{10,10});
        }else{click(live.canvas,{40,10});click(live.canvas,{40,40});click(live.canvas,{10,40});}}
        live.canvas.options.color=live.blue;
        if(mode==2)key(live.canvas,Qt::Key_Return);
        else if(mode==3){mouse(live.canvas,QEvent::MouseMove,{40,10});mouse(live.canvas,QEvent::MouseMove,{40,40});mouse(live.canvas,QEvent::MouseMove,{10,40});mouse(live.canvas,QEvent::MouseButtonRelease,{10,10});}
        else mouse(live.canvas,QEvent::MouseButtonRelease,mode==0?QPointF(25,25):QPointF(40,40));
        check(live.pixel(25,25)==live.blue&&live.owner->state_generation()==1,"all four Close geometries read current color at completion");
    }
    Fixture settings(2);auto& raster=*settings.owner->data.active_plane()->raster;for(int y=21;y<30;++y)for(int x=21;x<30;++x)raster.set_pixel(x,y,settings.blue);settings.canvas.refresh();settings.first_box();
    auto changed=settings.canvas.fill_settings;changed.close_fill.only_transparent=0;settings.canvas.set_fill_settings(changed);key(settings.canvas,Qt::Key_Return);
    check(settings.pixel(25,25)==settings.red,"OnlyTransparent is read live when the Close polygon completes");
    Fixture shift(2);shift.canvas.fill_settings.close_fill.include.mode=retas::IncludeFillMode::SpecifiedColors;shift.canvas.fill_settings.close_fill.include.enabled[1]=1;shift.first_box();key(shift.canvas,Qt::Key_Return,Qt::ShiftModifier);
    check(shift.pixel(25,25)==shift.red&&shift.pixel(20,25)==shift.green&&shift.canvas.fill_settings.close_fill.include.mode==retas::IncludeFillMode::SpecifiedColors,"Enter Shift suppresses IncludeFill for this operation without editing the provider");
    Fixture notify(2);int callbacks{};notify.canvas.pixels_changed=[&](QRect damage){++callbacks;check(notify.canvas.document_handoff_ready()&&notify.owner->state_generation()==1&&damage.contains(25,25),"Close notification observes committed history and cleared session");notify.canvas.cancel_gesture();};notify.first_box();key(notify.canvas,Qt::Key_Return);
    check(callbacks==1&&notify.pixel(25,25)==notify.red,"notification reentry cannot restore the old Close document");
    Fixture noop(2);noop.seed_redo();noop.points({{1,1},{10,1},{10,10},{1,10}});key(noop.canvas,Qt::Key_Return);
    check(noop.owner->can_redo()&&!noop.owner->can_undo()&&!noop.owner->modified()&&noop.canvas.document_handoff_ready(),"range without an enclosed component preserves redo and saved state");
}
}
int main(int argc,char** argv){QApplication app(argc,argv);try{geometry_and_history();cancellation_and_changes();live_options_and_notifications();std::cout<<checks<<" Close Fill geometry checks passed\n";return 0;}catch(const std::exception& e){std::cerr<<"after "<<checks<<" checks: "<<e.what()<<'\n';return 1;}}
