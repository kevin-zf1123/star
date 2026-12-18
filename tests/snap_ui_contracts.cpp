#include "main_window.hpp"
#include "platform_paths.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <QAction>
#include <QApplication>
#include <QMouseEvent>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
bool eq(const std::optional<retas::Rect>& a,retas::Rect b){return a&&a->x==b.x&&a->y==b.y&&a->width==b.width&&a->height==b.height;}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
void mouse(paintman::Canvas& view,QEvent::Type type,QPointF raw,Qt::KeyboardModifiers mods=Qt::NoModifier){
    QMouseEvent e(type,raw,raw,raw,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,mods);QApplication::sendEvent(&view,&e);
}
struct Fixture {
    std::shared_ptr<retas::Document> owner=std::make_shared<retas::Document>(retas::make_document(200,160,32,100));
    paintman::Canvas view{owner};std::vector<QString> errors;
    Fixture(){owner->data.layers[0].common.flags[2]=owner->data.active_plane()->common.flags[2]=1;view.line_tool_settings.pen_width_px=1;view.shape_tool_settings.pen_width_px=1;view.resize(222,182);view.set_view_transform(1,{});view.set_measure_visible(true);view.show();drain();
        owner->guide.records={{{50,0,100},1,0}};view.set_snap_settings({true,false});view.tool="SLRC";
        view.options.radius=.5;view.options.color=retas::Pixel::rgba8(200,30,50);view.pressure_enabled=false;
        view.error=[this](QString text){errors.push_back(text);};}
    void event(QEvent::Type type,QPointF doc,Qt::KeyboardModifiers mods=Qt::NoModifier){mouse(view,type,view.document_to_viewport().map(doc),mods);}
    void press(QPointF p,Qt::KeyboardModifiers m=Qt::NoModifier){event(QEvent::MouseButtonPress,p,m);}
    void move(QPointF p,Qt::KeyboardModifiers m=Qt::NoModifier){event(QEvent::MouseMove,p,m);}
    void release(QPointF p,Qt::KeyboardModifiers m=Qt::NoModifier){event(QEvent::MouseButtonRelease,p,m);}
    retas::Raster& raster(){return *owner->data.active_plane()->raster;}
};
void endpoint(){
    Fixture f;f.press({55.75,40.75});f.release({180.75,100.75});
    check(eq(f.view.selection(),retas::Rect{50,40,130,60}),"down hit uses integer client roundtrip while release miss retains continuous coordinates");
    check(f.owner->can_undo()&&!f.owner->modified()&&f.errors.empty(),"selection snap creates only selection history, without content dirty");
    Fixture retry;retry.press({80,40});retry.move({100,60});retry.release({55,80});
    check(eq(retry.view.selection(),retas::Rect{50,40,30,40}),"rectangle retries after initial and move misses, including the fresh release endpoint");
    Fixture final;final.press({80,40});final.release({55,80});
    check(eq(final.view.selection(),*retry.view.selection()),"release-only rectangle displacement updates selection without a mouseMove event");
    Fixture negative;negative.owner->guide.records[0].position.value=15;negative.press({80,40});mouse(negative.view,QEvent::MouseButtonRelease,{21.5,97});
    check(eq(negative.view.selection(),retas::Rect{15,40,65,35}),"negative fractional captured point subtracts the 22px drawable origin before truncating");
    Fixture shifted;shifted.press({55,40},Qt::ShiftModifier);shifted.release({55,80},Qt::ShiftModifier);
    check(eq(shifted.view.selection(),retas::Rect{50,40,5,5}),"Shift still allows down snap then applies native ratio constraint without later overlay snap");
    Fixture off;off.view.set_snap_settings({});off.press({80,40});off.view.set_snap_settings({true,false});off.release({55,80});
    check(eq(off.view.selection(),retas::Rect{55,40,25,40}),"opening snap after an unconfigured begin does not change that gesture");
    Fixture switched;switched.view.set_snap_settings({false,true});switched.press({80,40});switched.view.set_snap_settings({true,false});switched.release({55,80});
    check(eq(switched.view.selection(),retas::Rect{50,40,30,40}),"configured-at-begin uses either request bit while later stages read current effective flags");
    for(bool shared:{false,true}){
        Fixture hidden;if(shared)hidden.owner->guide.enabled=false;else hidden.view.set_guide_visible(false);
        hidden.press({80,40});hidden.release({55,80});
        check(eq(hidden.view.selection(),retas::Rect{55,40,25,40})&&hidden.view.snap_settings().guides,"view visibility and shared support gate each suppress candidates without clearing request bit");
    }
    Fixture grid;grid.view.set_snap_settings({false,true});grid.view.set_grid_visible(true);grid.owner->grid.spacing={20,0,100};grid.owner->grid.subdivisions=1;
    grid.press({43,43});grid.release({83,83});
    check(eq(grid.view.selection(),retas::Rect{40,40,40,40}),"Grid snaps both rectangle endpoints through the same per-view adapter");
    Fixture fractional;fractional.view.set_view_transform(1,{.25,.25});fractional.press({80.75,40.75});fractional.release({100.5,80.5});
    check(eq(fractional.view.selection(),retas::Rect{80,40,19,39}),"fractional Canvas fallback preserves continuous miss coordinates");
    Fixture reduced;reduced.view.set_view_transform(.5,{});reduced.owner->guide.records[0].position.value=-1;
    reduced.press({4,40});reduced.release({180,100});
    check(eq(reduced.view.selection(),retas::Rect{0,40,180,60}),"direct hit rounds the negative half scale before adding the positive view center");
    for(const auto* tag:{"LINE","SHAP"})for(bool shift:{false,true}){
        Fixture actual,expected;actual.view.tool=expected.view.tool=tag;expected.view.set_snap_settings({});
        actual.press({80,40});expected.press({80,40});actual.release({55,80},shift?Qt::ShiftModifier:Qt::NoModifier);
        expected.release({shift?55.0:50.0,80},shift?Qt::ShiftModifier:Qt::NoModifier);
        check(actual.raster().same_pixels(expected.raster())&&actual.owner->can_undo()&&actual.errors.empty(),"LINE/SHAP fresh release uses snap unless Shift bypasses it");
        actual.owner->undo();check(!actual.owner->can_undo(),"endpoint tool commits one history entry");
    }
}
void lasso_snap(){
    for(bool grid:{false,true}){
        Fixture f;f.view.tool="SLLA";f.view.select_lasso_settings.lasso=1;
        if(grid){f.view.set_snap_settings({false,true});f.view.set_grid_visible(true);f.owner->grid.spacing={20,0,100};f.owner->grid.subdivisions=1;}
        f.press(grid?QPointF(23,23):QPointF(55,40));f.move(grid?QPointF(63,23):QPointF(100,40));
        f.move(grid?QPointF(63,63):QPointF(100,80));f.release(grid?QPointF(23,63):QPointF(55,80));
        check(f.errors.empty()&&f.owner->region_selection.document_bounds()==(grid?retas::Rect{20,20,41,41}:retas::Rect{50,40,51,41}),"SLLA Guide/Grid snapping feeds native integer polygon vertices through the production gesture");
        f.owner->undo();check(!f.owner->region_selection.active(),"snapped SLLA polygon owns one selection history item");
    }
}
void raster_latch(){
    for(const auto* tag:{"PNCL","BRSH","ABRS","ERAS"})for(bool first_hit:{false,true}){
        Fixture f;f.view.tool=tag;f.view.brush_tool_settings.width_px=1;f.view.airbrush_tool_settings.width_px=3;f.view.eraser_tool_settings.width_px=1;
        f.owner->data.active_plane()->common.flags[2]=1;
        if(std::string_view(tag)=="ERAS")retas::fill_rectangle(f.raster(),{0,0,200,160},f.view.options.color);
        const auto before=f.raster();f.press(first_hit?QPointF(55,40):QPointF(80,40));f.move({55,60});f.move({55,80});f.release({55,100});
        const int x=first_hit?50:55,other=first_hit?55:50;
        check(f.errors.empty()&&f.owner->can_undo()&&f.raster().pixel(x,90)!=before.pixel(x,90)&&f.raster().pixel(other,90)==before.pixel(other,90),
            "raster constraints latch only on begin and produce the expected Guide column");
        f.owner->undo();check(f.raster().same_pixels(before),"one undo restores the complete constrained stroke");
        f.owner->redo();check(f.raster().pixel(x,90)!=before.pixel(x,90),"redo restores constrained pixels");
    }
    Fixture origin;origin.view.tool="BRSH";origin.view.brush_tool_settings.width_px=1;origin.owner->data.layers[0].common.x=10;
    origin.press({55,40});origin.move({55,60});origin.release({55,80});
    check(origin.raster().pixel(40,70).a&&!origin.raster().pixel(50,70).a,"canonical constraint projection subtracts a nonzero target origin exactly once");
    Fixture cancel;cancel.view.tool="BRSH";cancel.view.brush_tool_settings.width_px=1;cancel.press({55,40});cancel.view.cancel_gesture();
    cancel.press({80,40});cancel.move({55,60});cancel.move({55,80});cancel.release({55,100});
    check(cancel.raster().pixel(55,90).a&&!cancel.raster().pixel(50,90).a,"cancel clears the raster latch before the next initial miss");
}
void ruler_strokes(){
    for(const auto* tag:{"PNCL","BRSH","ABRS","ERAS"}){
        auto data=retas::decode_cel(retas_test::vector_ruler_render_fixture());
        data.layers.push_back(retas::make_document(64,32).layers.front());data.current_layer=1;
        auto owner=std::make_shared<retas::Document>(std::move(data));paintman::Canvas view(owner);
        view.resize(160,100);view.set_view_transform(1,{});view.set_snap_settings({false,false,true});view.tool=tag;
        view.options.color=retas::Pixel::rgba8(0,255,0);view.brush_tool_settings.width_px=1;view.airbrush_tool_settings.width_px=3;view.eraser_tool_settings.width_px=1;
        owner->data.active_plane()->common.flags[2]=1;int errors=0;view.error=[&](QString){++errors;};
        if(std::string_view(tag)=="ERAS")retas::fill_rectangle(*owner->data.active_plane()->raster,{0,0,64,32},view.options.color);
        const auto before=*owner->data.active_plane()->raster;
        const auto event=[&](QEvent::Type type,QPointF p){mouse(view,type,view.document_to_viewport().map(p));};
        event(QEvent::MouseButtonPress,{8,10});event(QEvent::MouseMove,{16,12});event(QEvent::MouseMove,{20,12});event(QEvent::MouseButtonRelease,{24,14});
        const auto after=*owner->data.active_plane()->raster;
        check(!errors&&after.pixel(20,8)!=before.pixel(20,8)&&after.pixel(20,14)==before.pixel(20,14),"all four Canvas tools consume decoded Ruler geometry and publish constrained pixels");
        owner->undo();check(owner->data.active_plane()->raster->same_pixels(before),"ruler gesture publishes exactly one reversible history record");
        owner->redo();const auto reopened=retas::decode_cel(retas::encode_cel(owner->data));
        check(reopened.active_plane()->raster->same_pixels(after),"ruler-constrained output survives native CEL save/reopen");
    }
}
void excluded(){
    Fixture select;select.view.tool="SLOB";select.press({50,40});select.release({55,80});
    check(select.owner->guide.records[0].position.value==55,"SLOB moves freely and never snaps back to its own Guide");
    Fixture create;create.view.tool="PNCL";mouse(create.view,QEvent::MouseButtonPress,{10,80});create.move({55,80});create.release({55,80});
    check(create.owner->guide.records.size()==2&&create.owner->guide.records.back().position.value==55,"ruler Guide creation bypasses drawing-tool snap");
}
void callback_replacement(){
    for(bool throwing:{false,true}){
        Fixture actual,expected;actual.view.tool=expected.view.tool="BRSH";
        actual.press({55,40});expected.press({55,40});actual.move({55,60});expected.move({55,60});
        actual.view.pixels_changed=[&](QRect){
            actual.view.pixels_changed={};actual.view.cancel_gesture();actual.press({120,40});
            if(throwing)throw std::runtime_error("old stroke notification");
        };
        actual.release({55,80});expected.release({55,80});
        check(!actual.view.document_handoff_ready()&&actual.owner->can_undo(),
            "post-commit notification can start a replacement stroke without publishing it");
        check(actual.errors.size()==std::size_t(throwing),"notification exception is reported without discarding either committed pixels or the replacement");
        expected.press({120,40});actual.release({55,120});expected.release({55,120});
        check(actual.raster().same_pixels(expected.raster())&&actual.owner->can_undo(),
            "old notification never overwrites replacement anchor or captured constraint latch");
        actual.owner->undo();check(actual.owner->can_undo(),"replacement adds its own single history entry");
        actual.owner->undo();check(!actual.owner->can_undo(),"two committed strokes undo independently");
    }
}
void menu(){
    QTemporaryDir files;const auto path=files.filePath("snap.cel");retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(retas::make_document(200,160)));
    paintman::MainWindow window;window.show();drain();window.open_file(path);auto* first=window.active_canvas();
    auto* guide=window.findChild<QAction*>("EDIT_SNAP_GUIDE");auto* grid=window.findChild<QAction*>("EDIT_SNAP_GRID");
    auto* ruler=window.findChild<QAction*>("EDIT_SNAP_RULER");
    check(ruler&&ruler->isEnabled()&&!ruler->isChecked(),"Ruler snap has an executable per-view command");
    ruler->trigger();check(first->snap_settings().rulers&&!first->document->modified(),"Ruler command changes view state without document history");ruler->trigger();
    check(guide&&grid&&guide->isEnabled()&&grid->isEnabled()&&!guide->isChecked()&&!grid->isChecked(),"native snap commands start independently unchecked");
    const auto before_grid=first->document->grid;const auto before_guide=first->document->guide;guide->trigger();grid->trigger();
    check(first->snap_settings()==retas::SnapSettings{true,true}&&!first->document->modified()&&!first->document->can_undo()
        &&first->document->grid==before_grid&&first->document->guide==before_guide,"command toggles change only per-view request bits");
    window.findChild<QAction*>("VIEW_GUIDE")->trigger();
    check(guide->isChecked()&&guide->isEnabled()&&!first->guide_visible,"hidden Guide leaves snap command checked and enabled");
    window.findChild<QAction*>("WINDOW_NEWCELWINDOW")->trigger();drain();auto* second=window.active_canvas();
    check(second&&second!=first&&second->document==first->document&&second->snap_settings()==retas::SnapSettings{}
        &&first->snap_settings()==retas::SnapSettings{true,true}&&!guide->isChecked()&&!grid->isChecked(),"duplicate view starts with native snap defaults and does not copy sibling request bits");
    guide->trigger();check(second->snap_settings()==retas::SnapSettings{true,false}&&first->snap_settings()==retas::SnapSettings{true,true},"sibling request bits remain independent");
}
}
int main(int argc,char** argv){QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);QStandardPaths::setTestModeEnabled(true);QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());QCoreApplication::setOrganizationName("PaintManSnapContracts");QCoreApplication::setApplicationName("Snap");
    try{endpoint();lasso_snap();raster_latch();ruler_strokes();excluded();callback_replacement();menu();std::cout<<"PASS "<<checks<<" Snap UI contracts\n";return 0;}
    catch(const std::exception& e){std::cerr<<"FAIL after "<<checks<<" checks: "<<e.what()<<"\n";return 1;}}
