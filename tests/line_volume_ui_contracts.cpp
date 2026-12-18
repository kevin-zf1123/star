#include "main_window.hpp"
#include "options/line_volume_options.hpp"
#include "vector_joint_line_fixture.hpp"
#include "options/line_color_options.hpp"
#include "options/fill_options.hpp"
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
#include <array>
#include <bit>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
void mouse(paintman::Canvas& c,QEvent::Type type,QPointF document){
    const auto p=c.document_to_viewport().map(document);
    QMouseEvent e(type,p,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&c,&e);
}
void key(paintman::Canvas& c,int code,const char* text=""){QKeyEvent e(QEvent::KeyPress,code,Qt::NoModifier,QString::fromLatin1(text));QApplication::sendEvent(&c,&e);}
void click(paintman::Canvas& c,QPointF p){mouse(c,QEvent::MouseButtonPress,p);mouse(c,QEvent::MouseButtonRelease,p);}
void rectangle(paintman::Canvas& c,QPointF a={20,20},QPointF b={60,60}){mouse(c,QEvent::MouseButtonPress,a);mouse(c,QEvent::MouseButtonRelease,b);}
void ring(paintman::Canvas& c,int mode,const std::vector<QPointF>& points){
    if(mode==2){for(auto p:points)click(c,p);key(c,Qt::Key_Return);}
    else {mouse(c,QEvent::MouseButtonPress,points.front());for(std::size_t i=1;i+1<points.size();++i)mouse(c,QEvent::MouseMove,points[i]);mouse(c,QEvent::MouseButtonRelease,points.back());}
}
const auto red=retas::Pixel::rgba8(201,30,45,127);
std::shared_ptr<retas::Document> fixture(int depth=32){auto data=retas::make_document(96,96,depth,100);data.active_plane()->common.flags[2]=1;data.active_plane()->raster->set_pixel(40,40,red);return std::make_shared<retas::Document>(std::move(data));}
void setup(paintman::Canvas& c,int mode=1){c.resize(240,240);c.set_view_transform(1,{});c.tool="LVOL";c.fill_settings.use_mm_for_tools=0;c.line_volume_settings.range.pen_type=mode;c.line_volume_settings.range.pen_width_px=30;c.line_volume_settings.add_px=2;}
retas::Raster& raster(retas::Document& d){return *d.data.active_plane()->raster;}
void drawing_width_gesture(){
    auto graph=joint_oracle::cases.at(1).source;
    graph.planes={{{0,1},{0},{0}},{{2,3},{1},{1}}};
    auto data=retas::decode_cel(joint_oracle::fixture(graph,32));
    data.dga=true;
    for(auto& plane:data.layers[0].planes)plane.common.flags[2]=1;
    auto doc=std::make_shared<retas::Document>(data);
    paintman::Canvas canvas(doc);setup(canvas);
    canvas.line_volume_settings.type=4;
    canvas.line_volume_settings.const_px=7;
    canvas.line_volume_settings.whole_line=1;
    mouse(canvas,QEvent::MouseButtonPress,{0,0});key(canvas,Qt::Key_Escape);
    mouse(canvas,QEvent::MouseButtonRelease,{32,32});
    check(doc->can_undo()&&canvas.document_handoff_ready(),"drawing width release publishes one undo step");
    const auto edited=retas::decode_vector_line_archive(doc->data.layers[0]);
    for(const auto& line:edited.lines)check(std::bit_cast<float>(line.value.half_width_bits)==56,
        "Const width reaches both marked drawing children through the canvas");
    const retas::Bytes name{'u','i'};
    doc->data.layers[0].common.name=name;
    doc->undo();
    check(doc->data.layers[0].common.name==name&&!doc->can_undo()&&doc->can_redo(),
        "canvas width Undo preserves a live owner rename");
    doc->redo();
    check(doc->data.layers[0].common.name==name&&!doc->can_redo(),"canvas width Redo also preserves the owner rename");
}
retas::DocumentData vertical_drawing_line(int pixel_x,int pixel_top,int pixel_bottom){
    const int x=pixel_x*16,top=pixel_top*16,bottom=pixel_bottom*16;
    joint_oracle::Graph g;
    g.vertices={{0,x,top,{0},{}},{1,x,bottom,{0},{}}};
    g.subs={{0,0,1,x,(top+bottom)/2,0,{},{}}};
    g.models={{0,{0},0,3,{x,top,x+1,bottom+1},{x-8,top-8,x+9,bottom+9},{}}};
    g.lines={{0,{{0,1}},0x41000000,0xffff000000000000ull,{x-8,top-8,x+9,bottom+9},{}}};
    g.planes={{{0,1},{0},{0}}};g.high_water={1,-1,0,0,-1,0};
    auto data=retas::decode_cel(joint_oracle::fixture(g,32));data.dga=true;
    data.layers.front().planes.front().common.flags[2]=1;
    return data;
}
void drawing_contour_keys(){
    // Only the third vertex of the contour extends across the vertical line.
    enum class Input { HeldEscape, ReleasedEscape, ReleasedReturn, DoubleClick, RightClick, OmitVertex, LassoEscape };
    for(auto input:{Input::HeldEscape,Input::ReleasedEscape,Input::ReleasedReturn,Input::DoubleClick,Input::RightClick,Input::OmitVertex,Input::LassoEscape}){
        auto doc=std::make_shared<retas::Document>(vertical_drawing_line(32,20,42));
        const bool lasso=input==Input::LassoEscape;
        paintman::Canvas canvas(doc);setup(canvas,lasso?3:2);
        canvas.line_volume_settings.type=4;canvas.line_volume_settings.const_px=7;canvas.line_volume_settings.whole_line=1;
        const std::array<QPointF,6> points{{{7,7},{19,10},{45,30},{19,48},{7,50},{7,7}}};
        if(lasso){
            mouse(canvas,QEvent::MouseButtonPress,points.front());
            for(std::size_t i=1;i<5;++i){
                mouse(canvas,QEvent::MouseMove,points[i]);if(i==2)key(canvas,Qt::Key_Escape);
            }
            mouse(canvas,QEvent::MouseButtonRelease,points[4]);
        }else{
            for(std::size_t i=0;i<points.size();++i){
                if(i==2&&input==Input::OmitVertex)continue;
                mouse(canvas,QEvent::MouseButtonPress,points[i]);
                if(i==2&&input==Input::HeldEscape)key(canvas,Qt::Key_Escape);
                mouse(canvas,QEvent::MouseButtonRelease,points[i]);
                if(i==2&&input==Input::DoubleClick){
                    mouse(canvas,QEvent::MouseButtonDblClick,points[i]);mouse(canvas,QEvent::MouseButtonRelease,points[i]);
                    check(canvas.document_handoff_ready()&&doc->can_undo(),"double-click completes the three-point drawing contour");
                    break;
                }
                if(i==2&&input==Input::ReleasedEscape)key(canvas,Qt::Key_Escape);
                if(i==2&&input==Input::ReleasedReturn){
                    key(canvas,Qt::Key_Return);
                    check(doc->can_undo()&&canvas.document_handoff_ready(),"Return delivered to the canvas closes the three-point drawing contour");
                    break;
                }
                if(i==2&&input==Input::RightClick){
                    const auto p=canvas.document_to_viewport().map(points[i]);
                    for(auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
                        QMouseEvent event(type,p,p,p,Qt::RightButton,
                            type==QEvent::MouseButtonPress?Qt::RightButton:Qt::NoButton,Qt::NoModifier);
                        QApplication::sendEvent(&canvas,&event);
                    }
                }
            }
        }
        const auto edited=retas::decode_vector_line_archive(doc->data.layers.front());
        const bool keeps_vertex=input!=Input::OmitVertex&&input!=Input::RightClick&&input!=Input::ReleasedEscape;
        check(std::bit_cast<float>(edited.lines.front().value.half_width_bits)==(keeps_vertex?56.f:8.f),
              "held Escape preserves the corner and a delivered Escape or right-click between vertices removes it");
    }
    struct ClosePoint {int dx,dy;bool closes;};
    for(const auto& point:std::array<ClosePoint,5>{{{7,0,true},{8,0,true},{9,0,false},{5,6,true},{6,6,false}}}){
        auto doc=std::make_shared<retas::Document>(vertical_drawing_line(32,20,42));paintman::Canvas canvas(doc);setup(canvas,2);
        canvas.line_volume_settings.type=4;canvas.line_volume_settings.const_px=7;canvas.line_volume_settings.whole_line=1;
        click(canvas,{7,7});click(canvas,{19,10});click(canvas,{45,30});
        click(canvas,{double(7+point.dx),double(7+point.dy)});
        check(canvas.document_handoff_ready()==point.closes&&doc->can_undo()==point.closes,
              "the drawing polygon closes inside the eight-pixel circle including its boundary");
    }
}
void drawing_contour_shift(){
    for(quint32 shift_key:{0u,0x38u,0x3cu}){
        auto doc=std::make_shared<retas::Document>(vertical_drawing_line(31,30,31));
        paintman::Canvas c(doc);setup(c,2);c.line_volume_settings.type=4;
        c.line_volume_settings.const_px=7;c.line_volume_settings.whole_line=1;
        click(c,{5,22});click(c,{12,12});
        const auto modifiers=shift_key?Qt::ShiftModifier:Qt::NoModifier;
        if(shift_key){
            QKeyEvent down(QEvent::KeyPress,Qt::Key_Shift,modifiers,0,shift_key,0);
            QApplication::sendEvent(&c,&down);
        }
        const auto p=c.document_to_viewport().map(QPointF(32,32));
        for(auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
            QMouseEvent corner(type,p,p,p,Qt::LeftButton,type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,modifiers);
            QApplication::sendEvent(&c,&corner);
        }
        if(shift_key){
            QKeyEvent up(QEvent::KeyRelease,Qt::Key_Shift,Qt::NoModifier,0,shift_key,0);
            QApplication::sendEvent(&c,&up);
        }
        click(c,{12,53});click(c,{5,48});click(c,{5,22});
#ifdef Q_OS_MACOS
        const bool constrained=shift_key==0x38;
#else
        const bool constrained=shift_key!=0;
#endif
        const auto edited=retas::decode_vector_line_archive(doc->data.layers.front());
        check(std::bit_cast<float>(edited.lines.front().value.half_width_bits)==(constrained?8.f:56.f),
              "the projected polygon corner excludes the one-pixel line only with the host Shift binding");
    }
}
void drawing_release_selection(){
    auto d=retas::decode_cel(joint_oracle::fixture(joint_oracle::cases.front().source,32));
    d.dga=true;
    for(auto& p:d.layers[0].planes)p.common.flags[2]=1;
    auto doc=std::make_shared<retas::Document>(d);
    paintman::Canvas canvas(doc);setup(canvas);
    canvas.line_volume_settings.type=4;canvas.line_volume_settings.const_px=7;canvas.line_volume_settings.whole_line=1;
    doc->set_region_selection(retas::rectangle_selection({50,50,2,2},{0,0},{64,64}));
    mouse(canvas,QEvent::MouseButtonPress,{0,0});
    doc->set_region_selection(retas::rectangle_selection({1,7,4,3},{0,0},{64,64}));
    mouse(canvas,QEvent::MouseButtonRelease,{31,31});
    const auto graph=retas::decode_vector_line_archive(doc->data.layers.front());
    check(doc->can_undo()&&std::bit_cast<float>(graph.lines[0].value.half_width_bits)==56&&
        std::bit_cast<float>(graph.lines[1].value.half_width_bits)==16,
        "width release collects the selection that is live at mouse up");
}
void gestures(){
    for(int depth:{32,64})for(int mode=0;mode<4;++mode){
        auto d=fixture(depth);paintman::Canvas c(d);setup(c,mode);const auto before=raster(*d);int errors{};c.error=[&](QString){++errors;};
        if(mode==0)click(c,{40,40});else if(mode==1)rectangle(c);else ring(c,mode,{{20,20},{60,20},{60,60},{20,60}});
        check(!errors&&d->state_generation()==1&&d->can_undo()&&c.document_handoff_ready(),"each 32/64-bit range executes once and releases its transient session");
        check(raster(*d).pixel(41,40)==red&&!raster(*d).pixel(42,40).a,"each range reaches the native one-round Add kernel");
        const auto after=raster(*d);d->undo();check(!d->can_undo()&&!d->modified()&&raster(*d).same_pixels(before),"one undo restores the entire range");d->redo();check(raster(*d).same_pixels(after),"redo restores exact range output");
    }
    auto d=fixture();auto other=*d->data.active_plane();other.raster->set_pixel(50,50,red);d->data.layers[0].planes.push_back(other);
    paintman::Canvas c(d);setup(c);mouse(c,QEvent::MouseButtonPress,{20,20});mouse(c,QEvent::MouseMove,{60,60});
    check(!d->can_undo()&&!d->modified()&&!raster(*d).pixel(41,40).a,"preview leaves all marked planes untouched");mouse(c,QEvent::MouseButtonRelease,{60,60});
    check(d->state_generation()==1&&raster(*d).pixel(41,40)==red&&d->data.layers[0].planes[1].raster->pixel(51,50)==red,"visible marked siblings publish as one history entry");
    d->undo();check(!d->can_undo()&&!raster(*d).pixel(41,40).a&&!d->data.layers[0].planes[1].raster->pixel(51,50).a,"single undo restores every marked sibling");
    c.line_volume_settings.add_px=1;const auto generation=d->state_generation();rectangle(c);
    check(d->state_generation()==generation&&!d->can_undo()&&d->can_redo(),"default one-pixel Add truncates to zero and preserves redo");
    c.line_volume_settings.add_px=2;rectangle(c,{70,70},{80,80});
    check(d->state_generation()==generation+1&&d->can_undo()&&!d->can_redo()&&d->modified(),"accepted empty-ink range still owns native history and clears redo");
    d->undo();check(!d->can_undo()&&!d->modified(),"empty-ink history is independently undoable");
    c.line_volume_settings.type=2;int errors{};c.error=[&](QString){++errors;};rectangle(c);
    check(errors==1&&c.document_handoff_ready()&&!d->can_undo(),"unsupported raster factor mode rejects at begin without fallback");
    auto high=retas::make_document(96,96,32,1e9);high.active_plane()->common.flags[2]=1;high.active_plane()->raster->set_pixel(40,40,red);
    auto huge=std::make_shared<retas::Document>(std::move(high));paintman::Canvas bounded(huge);setup(bounded);bounded.fill_settings.use_mm_for_tools=1;bounded.line_volume_settings.add_mm=2;
    int rejected{};bounded.error=[&](QString){++rejected;};rectangle(bounded);
    check(rejected==1&&bounded.document_handoff_ready()&&!huge->can_undo()&&!huge->modified()&&huge->state_generation()==0&&raster(*huge).pixel(40,40)==red,
        "extreme finite DPI returns an error without stranding capture or publishing history");
    auto small=fixture();paintman::Canvas sparse(small);setup(sparse,2);
    // Rebind after creating the small display cache: this tests range work,
    // not a gigabyte full-size presentation allocation for the sparse image.
    auto large=retas::make_document(16384,16384,32,100);large.active_plane()->common.flags[2]=1;
    auto large_owner=std::make_shared<retas::Document>(std::move(large));sparse.document=large_owner;sparse.set_selection(retas::Rect{8000,8000,1,1});
    int too_large{};sparse.error=[&](QString){++too_large;};ring(sparse,2,{{0,0},{16383,16383},{16380,16380}});
    check(too_large==1&&sparse.document_handoff_ready()&&!large_owner->can_undo()&&!large_owner->modified()&&raster(*large_owner).tiles.empty(),
        "near-full sparse point-list bbox rejects without a full-bbox mask scan");
    sparse.line_volume_settings.range.pen_type=0;rectangle(sparse,{0,0},{16383,16383});
    check(too_large==2&&sparse.document_handoff_ready()&&!large_owner->can_undo()&&raster(*large_owner).tiles.empty(),
        "long freehand diagonal rejects before scanning its full segment bbox");
    sparse.line_volume_settings.range.pen_type=1;sparse.set_selection({});rectangle(sparse,{0,0},{16383,16383});
    check(too_large==3&&sparse.document_handoff_ready()&&!large_owner->can_undo()&&raster(*large_owner).tiles.empty(),
        "huge rectangle reaches core budget rejection without constructing a filled mask");
    auto outside=fixture();paintman::Canvas off_image(outside);setup(off_image,2);int rejected_rows{};off_image.error=[&](QString){++rejected_rows;};
    ring(off_image,2,{{20,-1e9},{60,20},{20,60}});
    check(rejected_rows==1&&off_image.document_handoff_ready()&&!outside->can_undo()&&!outside->modified()&&raster(*outside).pixel(40,40)==red,
        "small clipped polygon with enormous negative source rows rejects before raw scanline recurrence");
}
void geometry_and_live_settings(){
    for(int mode=0;mode<4;++mode){
        auto d=fixture();paintman::Canvas c(d);setup(c,mode);c.set_selection(retas::Rect{41,35,5,10});
        if(mode==0)click(c,{40,40});else if(mode==1)rectangle(c);else ring(c,mode,{{20,20},{60,20},{60,60},{20,60}});
        check(d->can_undo()&&bool(raster(*d).pixel(41,40).a)==(mode!=1),"only rectangle selection narrows source work; other ranges retain masked-out neighboring ink");
        check(!raster(*d).pixel(39,40).a&&raster(*d).pixel(40,40)==red,"selection gates final writes while preserving source ink");
    }
    for(int mode:{2,3}){
        auto d=fixture();paintman::Canvas c(d);setup(c,mode);c.set_selection(retas::Rect{25,20,5,1});const auto before=raster(*d);
        ring(c,mode,{{20,20},{40,20},{60,20}});
        check(d->can_undo()&&raster(*d).same_pixels(before),"collinear empty polygon mask with overlapping selection backing still creates history");
        d->undo();c.set_selection(retas::Rect{20,50,10,10});ring(c,mode,{{20,20},{40,20},{60,20}});
        check(!d->can_undo()&&d->can_redo(),"disjoint selection and vertex bbox do not execute");
    }
    const auto run=[](int initial_add,int final_add,int final_width){
        auto d=fixture();paintman::Canvas c(d);setup(c,0);c.line_volume_settings.add_px=initial_add;
        mouse(c,QEvent::MouseButtonPress,{40,40});auto settings=c.line_volume_settings;settings.add_px=final_add;settings.range.pen_width_px=final_width;c.set_line_volume_settings(settings);
        mouse(c,QEvent::MouseButtonRelease,{40,40});check(d->can_undo(),"live parameter fixture executes");return raster(*d);
    };
    const auto expected=run(4,4,30),old=run(2,2,30),live=run(2,4,1);
    check(!expected.same_pixels(old)&&expected.same_pixels(live),"release reads live arithmetic but retains range width captured on press");
    auto d=fixture();paintman::Canvas c(d);setup(c);c.line_volume_settings.add_mm=1.1;
    mouse(c,QEvent::MouseButtonPress,{20,20});c.fill_settings.use_mm_for_tools=1;mouse(c,QEvent::MouseButtonRelease,{60,60});
    check(raster(*d).pixel(42,40)==red&&!raster(*d).pixel(43,40).a,"release reads current global units at document DPI");
    auto poly=fixture();paintman::Canvas p(poly);setup(p,2);click(p,{20,20});click(p,{60,20});
    auto settings=p.line_volume_settings;settings.range.pen_type=3;p.set_line_volume_settings(settings);mouse(p,QEvent::MouseMove,{60,60});mouse(p,QEvent::MouseButtonRelease,{20,60});
    check(poly->can_undo()&&raster(*poly).pixel(41,40)==red,"polygon-to-lasso provider switch preserves existing point list");
}
void cancellation_and_callbacks(){
    auto d=fixture();paintman::Canvas c(d);setup(c);int errors{};c.error=[&](QString){++errors;};
    mouse(c,QEvent::MouseButtonPress,{20,20});key(c,Qt::Key_Escape);mouse(c,QEvent::MouseButtonRelease,{60,60});
    check(!d->can_undo()&&c.document_handoff_ready(),"Esc cancels extent without history");
    mouse(c,QEvent::MouseButtonPress,{20,20});d->transact("external",[](retas::DocumentData& data){data.active_plane()->raster->set_pixel(1,1,red);});const auto generation=d->state_generation();mouse(c,QEvent::MouseButtonRelease,{60,60});
    check(d->state_generation()==generation&&!raster(*d).pixel(41,40).a&&raster(*d).pixel(1,1)==red&&c.document_handoff_ready(),"stale generation cannot overwrite an external edit");d->undo();c.refresh();
    mouse(c,QEvent::MouseButtonPress,{20,20});c.set_selection(retas::Rect{20,20,10,10});mouse(c,QEvent::MouseButtonRelease,{60,60});check(!d->can_undo()&&c.document_handoff_ready(),"selection change cancels pending range");c.set_selection({});
    mouse(c,QEvent::MouseButtonPress,{20,20});auto replacement=fixture();c.document=replacement;mouse(c,QEvent::MouseButtonRelease,{60,60});check(!d->can_undo()&&!replacement->can_undo()&&c.document_handoff_ready(),"document rebind leaves both owners untouched");c.document=d;c.refresh();
    int notified{};c.changed=[&]{++notified;};const auto before_errors=errors;
    c.pixels_changed=[&](QRect){c.pixels_changed={};mouse(c,QEvent::MouseButtonPress,{70,70});throw std::runtime_error("notification");};
    rectangle(c);check(d->can_undo()&&!c.document_handoff_ready()&&notified==0&&errors==before_errors+1,"throwing notification retains callback-created range without old completion");
    mouse(c,QEvent::MouseButtonRelease,{80,80});check(c.document_handoff_ready()&&notified==1,"new range finishes independently");d->undo();check(d->can_undo()&&raster(*d).pixel(41,40)==red,"undo of second no-pixel range preserves first edit");d->undo();check(!d->can_undo(),"reentrant ranges retain separate history boundaries");
    auto dying_doc=fixture();auto* dying=new paintman::Canvas(dying_doc);setup(*dying);QPointer<paintman::Canvas> alive(dying);
    dying->pixels_changed=[dying](QRect){delete dying;throw std::runtime_error("deleted");};rectangle(*dying);
    check(!alive&&dying_doc->can_undo()&&raster(*dying_doc).pixel(41,40)==red,"notification deletion retains committed result without stale Canvas access");
}
template<class T> T* find(QObject& owner,const char* name){auto* p=owner.findChild<T*>(name);check(p,"required UI object exists");return p;}
QAction* tool(paintman::MainWindow& w,const char* tag){for(auto* a:w.findChildren<QAction*>())if(a->data().toString()==tag)return a;throw std::runtime_error("tool missing");}
void command(paintman::MainWindow& w,const char* name){auto* action=find<QAction>(w,name);check(action->isEnabled(),"command enabled for typed provider");action->trigger();}
void production(const QString& directory){
    const auto config=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);QDir().mkpath(config);const auto cleanup=qScopeGuard([&]{QFile::remove(config+"/shortcut.rac");});
    auto bindings=retas::default_shortcuts();retas::write_file_atomic(paintman::native_path(config+"/shortcut.rac"),retas::encode_shortcuts(bindings));
    auto d=fixture();const auto path=directory+"/volume.tga";retas::write_file_atomic(paintman::native_path(path),retas::encode_tga(raster(*d),{false,32}));
    {
        paintman::MainWindow w;w.show();w.open_file(path);drain();auto* c=w.active_canvas();check(c,"production fixture opens");c->set_view_transform(1,{});c->setFocus();drain();auto owner=c->document;
        auto* options=dynamic_cast<paintman::LineVolumeOptions*>(find<QWidget>(w,"line-volume-options"));check(options,"typed LVOL provider exists");
        auto* line=dynamic_cast<paintman::LineColorOptions*>(find<QWidget>(w,"line-color-options"));check(line,"independent LCOL provider exists");const auto line_before=line->settings();const auto radius=c->options.radius;const auto color=c->options.color;
        tool(w,"BRSH")->trigger();key(*c,Qt::Key_J,"j");check(c->tool=="JINT","J first selects the preceding JointLine tool");key(*c,Qt::Key_J,"j");check(c->tool=="LVOL"&&tool(w,"LVOL")->isChecked()&&find<QTabWidget>(w,"tool-options-tabs")->currentWidget()==options,"J selects LVOL with its dedicated options tab");key(*c,Qt::Key_J,"j");check(c->tool=="LCOL","J cycles onward to LCOL");key(*c,Qt::Key_J,"j");check(c->tool=="JINT","J wraps to JointLine");key(*c,Qt::Key_J,"j");check(c->tool=="LVOL","J cycles onward to LineVolume");
        command(w,"SHORTCUT_TOOLOPTION_PLUS_LINESIZE");command(w,"SHORTCUT_TOOLOPTION_TOGGLE_PRESSUREON");command(w,"SHORTCUT_TOOLOPTION_TOGLLE_SYNCVIEWSCALE");
        check(c->line_volume_settings.range.pen_width_px==31&&c->line_volume_settings.range.pressure_on==1&&c->line_volume_settings.range.sync_view_scale==1&&c->line_volume_settings.add_px==1,"public range commands preserve operation amount");
        check(!find<QAction>(w,"SHORTCUT_TOOLOPTION_TOGGLE_CLOSEGAPON")->isEnabled()&&line->settings()==line_before&&c->options.radius==radius&&c->options.color==color,"unsupported public option has no fallback or other-provider side effects");
        auto* units=find<QComboBox>(*options,"line-volume-units");units->setCurrentIndex(1);check(c->fill_settings.use_mm_for_tools==1&&find<QComboBox>(*line,"line-color-units")->currentIndex()==1,"LVOL global units fan out to Canvas and line color");find<QComboBox>(*line,"line-color-units")->setCurrentIndex(0);check(units->currentIndex()==0&&c->fill_settings.use_mm_for_tools==0,"other provider units synchronize LVOL");
        find<QSpinBox>(*options,"line-volume-add-px")->setValue(2);find<QComboBox>(*options,"line-volume-form")->setCurrentIndex(1);
        command(w,"WINDOW_NEWCELWINDOW");drain();auto* sibling=w.active_canvas();check(sibling!=c&&sibling->document==owner&&sibling->line_volume_settings==options->settings(),"shared view inherits LVOL provider");sibling->set_view_transform(1,{});
        find<QSpinBox>(*options,"line-volume-add-px")->setValue(4);check(c->line_volume_settings.add_px==4&&sibling->line_volume_settings.add_px==4,"operation settings reach every shared view");
        const auto before=c->display_cache();rectangle(*sibling);drain();check(owner->can_undo()&&raster(*owner).pixel(42,40)==red&&c->display_cache()!=before&&c->display_cache()==sibling->display_cache(),"production edit refreshes both views from a single transaction");
        command(w,"EDIT_UNDO");drain();check(!owner->can_undo()&&!owner->modified()&&c->display_cache()==before&&c->display_cache()==sibling->display_cache(),"production undo restores both caches and clean state");command(w,"EDIT_REDO");check(raster(*owner).pixel(42,40)==red,"production redo restores line width");command(w,"EDIT_UNDO");
        mouse(*sibling,QEvent::MouseButtonPress,{20,20});tool(w,"BRSH")->trigger();mouse(*sibling,QEvent::MouseButtonRelease,{60,60});check(!owner->can_undo()&&sibling->document_handoff_ready(),"tool action cancels unfinished LVOL range");
    }
    {
        auto drawing=retas::decode_cel(joint_oracle::fixture(joint_oracle::cases.front().source,32));
        drawing.dga=true;for(auto& plane:drawing.layers.front().planes)plane.common.flags[2]=1;
        const auto path=directory+"/contour.dga";
        retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(drawing));
        paintman::MainWindow w;w.show();w.open_file(path);drain();tool(w,"LVOL")->trigger();
        auto* c=w.active_canvas();check(c,"drawing opens in the main window");
        c->set_view_transform(1,{});c->setFocus();drain();
        c->line_volume_settings.range.pen_type=2;c->line_volume_settings.type=4;
        c->line_volume_settings.const_px=7;c->line_volume_settings.whole_line=1;c->fill_settings.use_mm_for_tools=0;
        click(*c,{0,0});click(*c,{50,0});click(*c,{20,50});
        check(!c->document_handoff_ready()&&!c->document->can_undo(),"three drawing vertices await completion");
        QKeyEvent finish(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
        QApplication::sendEvent(&w,&finish);
        check(c->document_handoff_ready()&&c->document->can_undo(),"frame Return completes the focused drawing contour");
    }
    for(auto& b:bindings.tools)if(b.tag==0x4c564f4c)b.key='K';retas::write_file_atomic(paintman::native_path(config+"/shortcut.rac"),retas::encode_shortcuts(bindings));
    {
        paintman::MainWindow w;w.show();w.open_file(path);drain();auto* c=w.active_canvas();c->setFocus();drain();tool(w,"BRSH")->trigger();key(*c,Qt::Key_J,"j");check(c->tool=="JINT","custom LVOL binding leaves the earlier J tool available");key(*c,Qt::Key_K,"k");check(c->tool=="LVOL","custom RAC key selects LVOL");
    }
    for(auto& b:bindings.tools)if(b.tag==0x4c564f4c)b.key=0;retas::write_file_atomic(paintman::native_path(config+"/shortcut.rac"),retas::encode_shortcuts(bindings));
    {
        paintman::MainWindow w;w.show();w.open_file(path);drain();auto* c=w.active_canvas();c->setFocus();drain();tool(w,"BRSH")->trigger();key(*c,Qt::Key_K,"k");check(c->tool=="BRSH","disabled LVOL binding does not retain its custom key");tool(w,"LVOL")->trigger();check(c->tool=="LVOL","disabled shortcut leaves LVOL palette action available");
    }
}
}
int main(int argc,char** argv){
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("LineVolumeUi");QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir temp;if(!temp.isValid())return 1;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
    try{drawing_width_gesture();drawing_contour_keys();drawing_contour_shift();drawing_release_selection();gestures();geometry_and_live_settings();cancellation_and_callbacks();production(temp.path());std::cout<<"PASS "<<checks<<" LineVolume UI contracts\n";}
    catch(const std::exception& e){std::cerr<<"FAIL after "<<checks<<" checks: "<<e.what()<<'\n';return 1;}
}
