#include "../src/canvas/raster/native_offscreen.hpp"
#include "main_window.hpp"
#include "options/joint_line_options.hpp"
#include "vector_joint_line_fixture.hpp"
#include "retas/vector_geometry.hpp"
#include "options/line_volume_options.hpp"
#include "options/line_color_options.hpp"
#include "platform_paths.hpp"
#include "retas/tga.hpp"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QScopeGuard>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool b,const char* message){++checks;if(!b)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
void mouse(paintman::Canvas& c,QEvent::Type type,QPointF point){const auto p=c.document_to_viewport().map(point);QMouseEvent e(type,p,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&c,&e);}
void key(paintman::Canvas& c,int code,const char* text=""){QKeyEvent e(QEvent::KeyPress,code,Qt::NoModifier,QString::fromLatin1(text));QApplication::sendEvent(&c,&e);}
void click(paintman::Canvas& c,QPointF p){mouse(c,QEvent::MouseButtonPress,p);mouse(c,QEvent::MouseButtonRelease,p);}
void rectangle(paintman::Canvas& c,QPointF a={30,30},QPointF b={60,60}){mouse(c,QEvent::MouseButtonPress,a);mouse(c,QEvent::MouseButtonRelease,b);}
void ring(paintman::Canvas& c,int mode,const std::vector<QPointF>& points){if(mode==2){for(auto p:points)click(c,p);key(c,Qt::Key_Return);}else{mouse(c,QEvent::MouseButtonPress,points.front());for(std::size_t i=1;i+1<points.size();++i)mouse(c,QEvent::MouseMove,points[i]);mouse(c,QEvent::MouseButtonRelease,points.back());}}
const auto red=retas::Pixel::rgba8(201,30,45,127);
std::shared_ptr<retas::Document> fixture(int depth=32,double dpi=100){auto data=retas::make_document(96,96,depth,dpi);data.active_plane()->common.flags[2]=1;for(int x:{38,39,40,45,46,47})data.active_plane()->raster->set_pixel(x,40,red);return std::make_shared<retas::Document>(std::move(data));}
retas::Raster& raster(retas::Document& d){return *d.data.active_plane()->raster;}
void setup(paintman::Canvas& c,int mode=1){c.resize(240,240);c.set_view_transform(1,{});c.tool="JINT";c.fill_settings.use_mm_for_tools=0;c.joint_line_settings.range.pen_type=mode;c.joint_line_settings.line_width_px=1;}
void gestures(){
    for(int depth:{32,64})for(int mode=0;mode<4;++mode){
        auto d=fixture(depth);paintman::Canvas c(d);setup(c,mode);const auto before=raster(*d);int errors{};c.error=[&](QString){++errors;};c.options.color=retas::Pixel::rgba8(0,255,0);
        if(mode==0)click(c,{42,40});else if(mode==1)rectangle(c);else ring(c,mode,{{30,30},{60,30},{60,60},{30,60}});
        check(!errors&&d->state_generation()==1&&d->can_undo()&&d->modified()&&c.document_handoff_ready(),"all four 32/64-bit ranges commit one connector transaction");
        check(raster(*d).pixel(42,40)==red&&!raster(*d).pixel(42,41).a,"range reaches JointLine kernel and uses source endpoint color, not palette color");
        const auto after=raster(*d);d->undo();check(!d->can_undo()&&!d->modified()&&raster(*d).same_pixels(before),"one undo restores all connector writes");d->redo();check(raster(*d).same_pixels(after),"redo restores exact connector output");
    }
    auto d=fixture();paintman::Canvas c(d);setup(c);auto second=*d->data.active_plane();d->data.layers[0].planes.push_back(second);int notified{};c.changed=[&]{++notified;};
    mouse(c,QEvent::MouseButtonPress,{30,30});mouse(c,QEvent::MouseMove,{60,60});check(!d->can_undo()&&!raster(*d).pixel(42,40).a&&!d->data.layers[0].planes[1].raster->pixel(42,40).a,"preview does not edit either marked plane");mouse(c,QEvent::MouseButtonRelease,{60,60});
    check(d->state_generation()==1&&notified==1&&raster(*d).pixel(42,40)==red&&d->data.layers[0].planes[1].raster->pixel(42,40)==red,"marked siblings publish together with one notification and history entry");d->undo();check(!d->can_undo()&&!d->data.layers[0].planes[1].raster->pixel(42,40).a,"single undo restores every marked sibling");
    const auto generation=d->state_generation();rectangle(c,{70,70},{80,80});check(!d->can_undo()&&d->can_redo()&&d->state_generation()==generation,"range without connector leaves redo and history untouched");
}
void drawing_join_with_modifier(const std::string& selected){
    auto data=retas::decode_cel(joint_oracle::fixture(joint_oracle::cases.front().source,32));
    data.dga=true;for(auto& p:data.layers[0].planes)p.common.flags[2]=1;
    auto doc=std::make_shared<retas::Document>(data);paintman::Canvas canvas(doc);
    canvas.resize(240,240);canvas.set_view_transform(1,{});canvas.tool=selected;
    canvas.joint_line_settings.gather_vector_edge=1;canvas.joint_line_settings.range.pen_type=1;
    canvas.fill_settings.use_mm_for_tools=0;int colors=0;canvas.color_picked=[&](retas::Pixel){++colors;};
    QKeyEvent down(QEvent::KeyPress,Qt::Key_Alt,Qt::AltModifier,0,0x3a,0);
    QApplication::sendEvent(&canvas,&down);
    const auto dispatch=[&](QEvent::Type type,QPointF point,Qt::KeyboardModifiers modifiers){
        const auto at=canvas.document_to_viewport().map(point);
        QMouseEvent event(type,at,at,at,Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,modifiers);
        QApplication::sendEvent(&canvas,&event);
    };
    dispatch(QEvent::MouseButtonPress,{7,7},Qt::AltModifier);
    key(canvas,Qt::Key_Escape);
    QKeyEvent up(QEvent::KeyRelease,Qt::Key_Alt,Qt::NoModifier,0,0x3a,0);
    QApplication::sendEvent(&canvas,&up);
    dispatch(QEvent::MouseButtonRelease,{13,9},Qt::NoModifier);
    const auto joined=retas::decode_vector_line_archive(doc->data.layers[0]);
    check(doc->can_undo()&&joined.lines.size()==1&&joined.lines.front().value.members.size()==2&&
          colors==0&&canvas.tool==selected,"key release before mouse-up preserves the borrowed Join gesture");
    doc->undo();
    check(retas::decode_vector_line_archive(doc->data.layers[0]).lines.size()==2,"one Undo restores both joined lines");

}
void primitive_option_routing(){
    for(const auto* tag:{"SHAP","PLLN","CURV"
#ifdef Q_OS_MACOS
                        ,"LINE"
#endif
        }){
        auto data=retas::decode_cel(joint_oracle::fixture(joint_oracle::cases.front().source,32));
        data.dga=true;auto doc=std::make_shared<retas::Document>(std::move(data));
        paintman::Canvas c(doc);c.resize(240,240);c.set_view_transform(1,{});c.tool=tag;
        c.polyline_tool_settings.create_line=1;c.polyline_tool_settings.create_fill=0;c.polyline_tool_settings.curve=0;
        c.shape_tool_settings.shape_type=0;c.shape_tool_settings.create_line=1;c.shape_tool_settings.create_fill=0;
        c.shape_tool_settings.use_rotate=0;
        int picks=0;c.color_picked=[&](retas::Pixel){++picks;};
        QString error;c.error=[&](const QString& message){error=message;};
        const auto pointer=[&](QEvent::Type kind,QPointF p,Qt::KeyboardModifiers mod){
            const auto at=c.document_to_viewport().map(p);
            QMouseEvent e(kind,at,at,at,Qt::LeftButton,kind==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,mod);
            QApplication::sendEvent(&c,&e);
        };
        const auto alt=[&](bool pressed){
            QKeyEvent e(pressed?QEvent::KeyPress:QEvent::KeyRelease,Qt::Key_Alt,
                        pressed?Qt::AltModifier:Qt::NoModifier,0,c.tool=="LINE"?0x3d:0x3a,0);
            QApplication::sendEvent(&c,&e);
        };
        // Curve asks for a control point after the first mouse-up. A key
        // change in that stage must reach the open curve instead of a new tool.
        const bool curve=c.tool=="CURV";
        if(!curve)alt(true);
        const auto initial=curve?Qt::NoModifier:Qt::AltModifier;
        pointer(QEvent::MouseButtonPress,curve?QPointF(8,30):QPointF(6,18),initial);
        pointer(QEvent::MouseButtonRelease,curve?QPointF(394/16.,194/16.):QPointF(30,24),initial);
        if(curve){
            alt(true);const QPointF control(154/16.,471/16.);
            pointer(QEvent::MouseButtonPress,control,Qt::AltModifier);
            pointer(QEvent::MouseButtonRelease,control,Qt::AltModifier);
        }else if(c.tool=="PLLN"){
            pointer(QEvent::MouseButtonPress,{30,24},Qt::AltModifier);
            pointer(QEvent::MouseButtonRelease,{30,24},Qt::AltModifier);
            QKeyEvent confirm(QEvent::KeyPress,Qt::Key_Return,Qt::AltModifier);QApplication::sendEvent(&c,&confirm);
        }
        alt(false);
        if(!error.isEmpty())throw std::runtime_error(error.toStdString());
        const auto after=retas::decode_vector_line_archive(doc->data.layers[0]);
        check(after.lines.size()==3&&picks==0&&doc->can_undo(),"the active drawing primitive finishes with Option held");
        if(curve){
#ifdef Q_OS_MACOS
            check(after.subcurves.size()==4,"Mac canvas subdivides the stored thirty-degree quadratic");
#else
            check(after.subcurves.size()==3,"Win32 canvas keeps the quadratic just below thirty degrees");
#endif
        }
        doc->undo();check(retas::decode_vector_line_archive(doc->data.layers[0]).lines.size()==2,"the primitive is a single undo step");
    }
}
void vector_line_gestures(){
    const auto& sample=joint_oracle::cases.front();
    for(const auto family:{0x22100000u,0x24400000u}){
        auto doc=std::make_shared<retas::Document>(retas::decode_cel(joint_oracle::fixture(sample.source,32,family)));
        paintman::Canvas canvas(doc);
        setup(canvas);
        QString error;
        canvas.error=[&](const QString& message){error=message;};
        canvas.joint_line_settings.gather_vector_edge=1;
        const auto before=retas::encode_cel(doc->data);
        rectangle(canvas,{7,7},{13,9});
        if(!error.isEmpty())throw std::runtime_error(error.toStdString());
        const auto joined=retas::decode_vector_line_archive(doc->data.layers.front());
        check(joined.lines.size()==1&&joined.vertices.size()==3&&joined.vertices[1].value.x==160,
            "Canvas gathers both endpoints into one vector line at their midpoint");
        doc->undo();
        check(retas::encode_cel(doc->data)==before&&!doc->can_undo(),"Undo restores both original vector lines");

        canvas.tool="LVOL";
        canvas.line_volume_settings.range.pen_type=1;
        canvas.line_volume_settings.type=4;
        canvas.line_volume_settings.const_px=6;
        canvas.line_volume_settings.whole_line=1;
        rectangle(canvas,{0,0},{30,16});
        if(!error.isEmpty())throw std::runtime_error(error.toStdString());
        const auto widened=retas::decode_vector_line_archive(doc->data.layers.front());
        check(widened.lines.size()==2&&widened.lines[0].value.half_width_bits==std::bit_cast<std::uint32_t>(48.f)
            &&widened.lines[1].value.half_width_bits==std::bit_cast<std::uint32_t>(48.f),
            "Canvas applies constant six-pixel width to both selected vector lines");
        doc->undo();
        canvas.set_selection_view_orientation(45,false,false);
        rectangle(canvas,{-12,4},{24,4});
        if(!error.isEmpty())throw std::runtime_error(error.toStdString());
        check(retas::decode_vector_line_archive(doc->data.layers.front()).lines[0].value.half_width_bits==std::bit_cast<std::uint32_t>(48.f),
            "screen rectangle in a rotated view reaches lines away from the document-space diagonal");
        const auto after=retas::encode_cel(doc->data);
        doc->undo();
        check(retas::encode_cel(doc->data)==before&&!doc->can_undo(),"Undo restores original vector widths");
        doc->redo();
        check(retas::encode_cel(doc->data)==after,"Redo restores vector width records");
    }
}
void smooth_gesture(){
    const auto& sample=joint_oracle::cases.front();
    auto doc=std::make_shared<retas::Document>(retas::decode_cel(joint_oracle::fixture(sample.expected,32)));
    paintman::Canvas canvas(doc);setup(canvas);
    doc->data.layers[0].current_plane=-1;
    canvas.tool="LSMT";canvas.line_smooth_settings.pen_type=0;
    canvas.line_smooth_settings.pen_width_px=3;canvas.line_smooth_settings.pressure_on=false;
    const auto baseline=canvas.display_cache().copy();
    mouse(canvas,QEvent::MouseButtonPress,{10.9375,10.9375});
    check(canvas.display_cache()==baseline,"freehand range Down must not paint the held mask");
    mouse(canvas,QEvent::MouseMove,{14.9375,10.9375});
    check(canvas.display_cache().pixel(10,9)!=baseline.pixel(10,9)&&canvas.display_cache().pixel(16,10)==baseline.pixel(16,10),
        "held range shows the 1-bit circle stamp at the native subpixel boundary");
    canvas.cancel_gesture();
    check(canvas.display_cache()==baseline&&!doc->can_undo(),"cancelling a held range restores the display without history");
    canvas.tool="LSMT";canvas.line_smooth_settings.pen_type=1;
    canvas.line_smooth_settings.whole_line=1;canvas.line_smooth_settings.smooth_corner=1;
    QString error;canvas.error=[&](const QString& text){error=text;};
    mouse(canvas,QEvent::MouseButtonPress,{0,0});
    key(canvas,Qt::Key_Escape);
    mouse(canvas,QEvent::MouseMove,{30,20});
    check(!doc->can_undo(),"smoothing range preview does not edit geometry");
    mouse(canvas,QEvent::MouseButtonRelease,{30,20});
    if(!error.isEmpty())throw std::runtime_error(error.toStdString());
    check(doc->can_undo()&&retas::decode_vector_line_archive(doc->data.layers[0]).subcurves.size()==1,
        "releasing the smoothing rectangle merges the adjacent spans");
    doc->undo();
    check(retas::decode_vector_line_archive(doc->data.layers[0]).subcurves.size()==2,"smooth gesture undo restores input topology");
}
void high_dpi_history(){
    using namespace retas;auto data=make_document(64,48,32,100);auto& plane=*data.active_plane();plane.common.width=128;plane.common.height=96;plane.common.resolution=200;plane.common.flags[2]=1;plane.raster=Raster(128,96,32,200);
    const auto black=Pixel::rgba8(0,0,0);for(int y=37;y<=43;++y){for(int x=10;x<=40;++x)plane.raster->set_pixel(x,y,black);for(int x=50;x<=100;++x)plane.raster->set_pixel(x,y,black);}
    auto sibling=plane;sibling.common.depth=8;sibling.raster=Raster(128,96,8,200);for(int y=37;y<=43;++y){for(int x=10;x<=40;++x)offscreen_detail::store_color(*sibling.raster,x,y,black);for(int x=50;x<=100;++x)offscreen_detail::store_color(*sibling.raster,x,y,black);}data.layers[0].planes.push_back(std::move(sibling));
    auto owner=std::make_shared<Document>(data);paintman::Canvas c(owner);setup(c);c.joint_line_settings.gap_px=8;int errors{};c.error=[&](QString){++errors;};
    mouse(c,QEvent::MouseButtonPress,{0,0});key(c,Qt::Key_Escape);mouse(c,QEvent::MouseButtonRelease,{64,48});check(!owner->can_undo()&&encode_cel(owner->data)==encode_cel(data),"cancelled high-DPI range publishes neither contour nor sibling writes");
    rectangle(c,{0,0},{64,48});check(!errors&&owner->can_undo()&&owner->state_generation()==1&&raster(*owner).pixel(45,39)==black&&raster_stroke_surface_pixel(*owner->data.layers[0].planes[1].raster,45,39).a==65535,"actual Canvas high-DPI JINT publishes32-bit and8-bit contour workers in one history group");
    const auto result=owner->data;const auto saved=decode_cel(encode_cel(result));check(saved.layers[0].planes[0].raster->same_pixels(*result.layers[0].planes[0].raster)&&saved.layers[0].planes[1].raster->same_pixels(*result.layers[0].planes[1].raster),"high-DPI compound output survives native CEL save and reopen");
    owner->undo();check(encode_cel(owner->data)==encode_cel(data)&&!owner->can_undo(),"one Undo restores every high-DPI target and its metadata");owner->redo();check(encode_cel(owner->data)==encode_cel(result),"Redo restores exact high-DPI compound output");
    owner->undo();c.set_selection(Rect{0,0,16,48});rectangle(c,{0,0},{64,48});check(!owner->can_undo()&&owner->can_redo(),"high-DPI Canvas range and current selection jointly reject denied connector endpoints");
}
void frozen_parameters(){
    auto d=fixture();paintman::Canvas c(d);setup(c,0);mouse(c,QEvent::MouseButtonPress,{42,40});
    auto settings=c.joint_line_settings;settings.gap_px=1;settings.range.pen_width_px=1;settings.gather_vector_edge=1;c.set_joint_line_settings(settings);c.fill_settings.use_mm_for_tools=1;
    mouse(c,QEvent::MouseButtonRelease,{42,40});check(d->can_undo()&&raster(*d).pixel(42,40)==red,"begin freezes gap, gather, range width and units despite subsequent provider changes");d->undo();
    int errors{};c.error=[&](QString){++errors;};click(c,{42,40});check(errors==1&&!d->can_undo()&&c.document_handoff_ready(),"new gesture observes the now-unsupported Gather raster setting");
    settings.gather_vector_edge=0;settings.range.pen_type=1;c.set_joint_line_settings(settings);c.fill_settings.use_mm_for_tools=0;rectangle(c);check(!d->can_undo()&&!raster(*d).pixel(42,40).a,"next gesture uses new short Gap that cannot bridge this fixture");
    auto metric=fixture();paintman::Canvas m(metric);setup(m);m.fill_settings.use_mm_for_tools=1;m.joint_line_settings.gap_mm=2;m.joint_line_settings.line_width_mm=.1;
    mouse(m,QEvent::MouseButtonPress,{30,30});auto changed=m.joint_line_settings;changed.line_width_mm=2;changed.line_width_px=20;m.set_joint_line_settings(changed);m.fill_settings.use_mm_for_tools=0;mouse(m,QEvent::MouseButtonRelease,{60,60});
    check(metric->can_undo()&&metric->modified()&&!raster(*metric).pixel(42,40).a,"frozen metric width truncates to zero but still creates connector history after units change");metric->undo();check(!metric->can_undo()&&!metric->modified(),"zero-width history is undoable without changing artwork");
    auto polygon=fixture();paintman::Canvas p(polygon);setup(p,2);click(p,{30,30});click(p,{60,30});auto next=p.joint_line_settings;next.range.pen_type=3;next.gap_px=1;p.set_joint_line_settings(next);mouse(p,QEvent::MouseMove,{60,60});mouse(p,QEvent::MouseButtonRelease,{30,60});
    check(polygon->can_undo()&&raster(*polygon).pixel(42,40)==red,"2-to-3 switch retains stored points and original operation snapshot");
}
void geometry_gates(){
    auto d=fixture();paintman::Canvas c(d);setup(c);rectangle(c,{40,39},{45,41});
    check(d->can_undo()&&raster(*d).pixel(44,40)==red,"plain rectangle may connect to q on the inflated one-pixel outer ring");
    d->undo();c.set_selection(retas::Rect{0,0,96,96});rectangle(c,{40,39},{45,41});check(!d->can_undo()&&d->can_redo(),"selected rectangle gates q to actual rectangle intersection even with a larger selection");
    for(int mode:{0,2,3}){
        auto owner=fixture();paintman::Canvas p(owner);setup(p,mode);p.joint_line_settings.range.pen_width_px=4;
        if(mode==0)click(p,{42,40});else ring(p,mode,{{40,39},{44,39},{44,41},{40,41}});
        check(!owner->can_undo()&&!raster(*owner).pixel(42,40).a,"freehand and point-list ranges always gate q with their completed masks");
    }
    auto limited=fixture();paintman::Canvas l(limited);setup(l,1);l.set_selection(retas::Rect{40,40,6,1});rectangle(l);
    check(limited->can_undo()&&raster(*limited).pixel(42,40)==red,"selected one-row rectangle retains inflated endpoint-neighbor source evidence");
}
void cancellation_and_limits(){
    auto d=fixture();paintman::Canvas c(d);setup(c);int errors{};c.error=[&](QString){++errors;};
    mouse(c,QEvent::MouseButtonPress,{30,30});key(c,Qt::Key_Escape);mouse(c,QEvent::MouseButtonRelease,{60,60});check(!d->can_undo()&&c.document_handoff_ready(),"Esc cancels uncommitted JointLine extent");
    mouse(c,QEvent::MouseButtonPress,{30,30});d->transact("external",[](retas::DocumentData& data){data.active_plane()->raster->set_pixel(1,1,red);});const auto generation=d->state_generation();mouse(c,QEvent::MouseButtonRelease,{60,60});check(d->state_generation()==generation&&!raster(*d).pixel(42,40).a&&raster(*d).pixel(1,1)==red,"stale completion preserves external edit");d->undo();c.refresh();
    mouse(c,QEvent::MouseButtonPress,{30,30});auto replacement=fixture();c.document=replacement;mouse(c,QEvent::MouseButtonRelease,{60,60});check(!d->can_undo()&&!replacement->can_undo()&&c.document_handoff_ready(),"document rebind leaves both owners unchanged");c.document=d;c.refresh();
    int notified{};c.changed=[&]{++notified;};const auto previous_errors=errors;c.pixels_changed=[&](QRect){c.pixels_changed={};mouse(c,QEvent::MouseButtonPress,{70,70});throw std::runtime_error("notification");};rectangle(c);
    check(d->can_undo()&&!c.document_handoff_ready()&&notified==0&&errors==previous_errors+1,"old completion cannot cancel a callback-created range after notification throws");mouse(c,QEvent::MouseButtonRelease,{80,80});check(c.document_handoff_ready()&&d->can_undo(),"callback-created no-connector range finishes without extra history");d->undo();check(!d->can_undo(),"reentrant empty range keeps original undo boundary");
    auto dying_doc=fixture();auto* dying=new paintman::Canvas(dying_doc);setup(*dying);QPointer<paintman::Canvas> alive(dying);dying->pixels_changed=[dying](QRect){delete dying;throw std::runtime_error("deleted");};rectangle(*dying);check(!alive&&dying_doc->can_undo()&&raster(*dying_doc).pixel(42,40)==red,"deleting Canvas from notification preserves committed connector");
    auto huge=fixture(32,1e9);paintman::Canvas bounded(huge);setup(bounded);bounded.fill_settings.use_mm_for_tools=1;int rejected{};bounded.error=[&](QString){++rejected;};rectangle(bounded);check(rejected==1&&!huge->can_undo()&&bounded.document_handoff_ready(),"extreme finite metric input rejects without stranded range or history");
    auto negative=fixture();paintman::Canvas n(negative);setup(n,2);n.error=[&](QString){++rejected;};ring(n,2,{{30,-100000},{60,30},{30,60}});
    check(rejected==1&&negative->can_undo()&&raster(*negative).pixel(42,40)==red&&n.document_handoff_ready(),
          "off-image JointLine polygon connects the gap and releases the gesture");
}
template<class T> T* find(QObject& owner,const char* name){auto* p=owner.findChild<T*>(name);++checks;if(!p)throw std::runtime_error(std::string("Missing production control: ")+name);return p;}
QAction* tool(paintman::MainWindow& w,const char* tag){for(auto* a:w.findChildren<QAction*>())if(a->data().toString()==tag)return a;throw std::runtime_error("tool missing");}
void command(paintman::MainWindow& w,const char* name){auto* a=find<QAction>(w,name);check(a->isEnabled(),"typed public command is enabled");a->trigger();}
void production(const QString& directory){
    const auto config=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);QDir().mkpath(config);const auto cleanup=qScopeGuard([&]{QFile::remove(config+"/shortcut.rac");});auto bindings=retas::default_shortcuts();retas::write_file_atomic(paintman::native_path(config+"/shortcut.rac"),retas::encode_shortcuts(bindings));
    auto document=fixture();const auto path=directory+"/joint.tga";retas::write_file_atomic(paintman::native_path(path),retas::encode_tga(raster(*document),{false,32}));
    {
        paintman::MainWindow w;w.show();w.open_file(path);drain();auto* c=w.active_canvas();check(c,"production raster opens");c->set_view_transform(1,{});c->setFocus();drain();auto owner=c->document;
        auto* options=dynamic_cast<paintman::JointLineOptions*>(find<QWidget>(w,"joint-line-options"));check(options,"JointLine typed provider exists");auto* volume=dynamic_cast<paintman::LineVolumeOptions*>(find<QWidget>(w,"line-volume-options"));check(volume,"LineVolume remains independent");const auto volume_before=volume->settings();const auto color=c->options.color;
        tool(w,"BRSH")->trigger();for(const auto* tag:{"JINT","LVOL","LCOL","JINT"}){key(*c,Qt::Key_J,"j");check(c->tool==tag&&tool(w,tag)->isChecked(),"J cycles all three native registered tools in order");}
        check(find<QTabWidget>(w,"tool-options-tabs")->currentWidget()==options,"JointLine selection reveals its dedicated parameter page");
        command(w,"SHORTCUT_TOOLOPTION_PLUS_GAP");command(w,"SHORTCUT_TOOLOPTION_PLUS_JOINTLINESIZE");check(c->joint_line_settings.gap_px==6&&c->joint_line_settings.line_width_px==3&&c->joint_line_settings.range.pen_width_px==30,"gap and joint width commands reach only their own fields");command(w,"SHORTCUT_TOOLOPTION_MINUS_GAP");command(w,"SHORTCUT_TOOLOPTION_MINUS_JOINTLINESIZE");command(w,"SHORTCUT_TOOLOPTION_PLUS_LINESIZE");
        check(c->joint_line_settings.gap_px==5&&c->joint_line_settings.line_width_px==2&&c->joint_line_settings.range.pen_width_px==31&&volume->settings()==volume_before&&c->options.color==color,"range command preserves arithmetic, LineVolume and current color");
        check(!find<QAction>(w,"SHORTCUT_TOOLOPTION_TOGGLE_CLOSEGAPON")->isEnabled(),"unsupported Fill command has no JointLine fallback");auto* units=find<QComboBox>(*options,"joint-line-units");units->setCurrentIndex(1);check(c->fill_settings.use_mm_for_tools==1&&find<QComboBox>(*volume,"line-volume-units")->currentIndex()==1,"JointLine units synchronize other providers");find<QComboBox>(*volume,"line-volume-units")->setCurrentIndex(0);check(units->currentIndex()==0&&c->fill_settings.use_mm_for_tools==0,"other providers synchronize JointLine units");
        check(find<QAction>(w,"SHORTCUT_TOOLOPTION_PLUS_GAP")->text()=="增加接线距离","Gap menu names the active JointLine operation");
        tool(w,"BRSH")->trigger();check(!find<QAction>(w,"SHORTCUT_TOOLOPTION_PLUS_JOINTLINESIZE")->isEnabled(),"JointLine width command is disabled for generic Brush");tool(w,"JINT")->trigger();
        tool(w,"BRSH")->trigger();auto* gap_action=find<QAction>(w,"SHORTCUT_TOOLOPTION_PLUS_GAP");bool switched{};
        const auto connection=QObject::connect(gap_action,&QAction::changed,&w,[&]{if(!switched&&gap_action->text()=="增加接线距离"){switched=true;tool(w,"BRSH")->trigger();}});
        tool(w,"JINT")->trigger();QObject::disconnect(connection);check(switched&&c->tool=="BRSH"&&gap_action->text()=="增加补缝距离","label notification cannot overwrite callback-selected newer tool state");tool(w,"JINT")->trigger();
        find<QComboBox>(*options,"joint-line-form")->setCurrentIndex(1);find<QSpinBox>(*options,"joint-line-width-px")->setValue(1);command(w,"WINDOW_NEWCELWINDOW");drain();auto* sibling=w.active_canvas();check(sibling!=c&&sibling->document==owner&&sibling->joint_line_settings==options->settings(),"new shared view inherits JointLine settings");sibling->set_view_transform(1,{});
        const auto before=c->display_cache();mouse(*sibling,QEvent::MouseButtonPress,{30,30});find<QSpinBox>(*options,"joint-line-gap-px")->setValue(1);units->setCurrentIndex(1);mouse(*sibling,QEvent::MouseButtonRelease,{60,60});drain();
        check(owner->can_undo()&&raster(*owner).pixel(42,40)==red&&c->display_cache()!=before&&c->display_cache()==sibling->display_cache(),"production gesture preserves captured operation despite global provider updates and refreshes all views");check(c->joint_line_settings.gap_px==1&&sibling->joint_line_settings.gap_px==1,"new provider values fan out for the next gesture");
        command(w,"EDIT_UNDO");drain();check(!owner->can_undo()&&!owner->modified()&&c->display_cache()==before&&c->display_cache()==sibling->display_cache(),"production undo restores both shared caches");command(w,"EDIT_REDO");check(raster(*owner).pixel(42,40)==red,"production redo restores connector");command(w,"EDIT_UNDO");
        mouse(*sibling,QEvent::MouseButtonPress,{30,30});tool(w,"BRSH")->trigger();mouse(*sibling,QEvent::MouseButtonRelease,{60,60});check(!owner->can_undo()&&sibling->document_handoff_ready(),"tool switch cancels JointLine preview");
    }
    for(auto& b:bindings.tools)if(b.tag==0x4a494e54)b.key='K';retas::write_file_atomic(paintman::native_path(config+"/shortcut.rac"),retas::encode_shortcuts(bindings));
    {
        paintman::MainWindow w;w.show();w.open_file(path);drain();auto* c=w.active_canvas();c->setFocus();drain();tool(w,"BRSH")->trigger();key(*c,Qt::Key_J,"j");check(c->tool=="LVOL","custom JointLine binding leaves remaining J group intact");key(*c,Qt::Key_K,"k");check(c->tool=="JINT","custom RAC binding selects JointLine");
    }
    for(auto& b:bindings.tools)if(b.tag==0x4a494e54)b.key=0;retas::write_file_atomic(paintman::native_path(config+"/shortcut.rac"),retas::encode_shortcuts(bindings));
    {
        paintman::MainWindow w;w.show();w.open_file(path);drain();auto* c=w.active_canvas();c->setFocus();drain();tool(w,"BRSH")->trigger();key(*c,Qt::Key_K,"k");check(c->tool=="BRSH","disabled JointLine key does not retain former custom key");tool(w,"JINT")->trigger();check(c->tool=="JINT","palette entry remains available with shortcut disabled");
    }
}
}
int main(int argc,char** argv){QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("JointLineUi");QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;if(!temp.isValid())return 1;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{for(const auto* tool:{"PEN ","ERAS","LINE","CURV","JINT"})drawing_join_with_modifier(tool);primitive_option_routing();smooth_gesture();vector_line_gestures();high_dpi_history();gestures();frozen_parameters();geometry_gates();cancellation_and_limits();production(temp.path());std::cout<<"PASS "<<checks<<" JointLine UI contracts\n";}
    catch(const std::exception& e){std::cerr<<"FAIL after "<<checks<<" checks: "<<e.what()<<'\n';return 1;}}
