#include "canvas/canvas.hpp"
#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPushButton>
#include <QWindow>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
int checks{};
void check(bool ok,const char* message){++checks;if(!ok)throw std::runtime_error(message);}
void mouse(paintman::Canvas& c,QEvent::Type type,QPointF doc,Qt::KeyboardModifiers mods=Qt::NoModifier){
    const auto point=c.document_to_viewport().map(doc);
    QMouseEvent event(type,point,point,point,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                      type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,mods);
    QApplication::sendEvent(&c,&event);
}
void click(paintman::Canvas& c,QPointF point,Qt::KeyboardModifiers mods=Qt::NoModifier){mouse(c,QEvent::MouseButtonPress,point,mods);mouse(c,QEvent::MouseButtonRelease,point,mods);}
void key(paintman::Canvas& c,int code){QKeyEvent event(QEvent::KeyPress,code,Qt::NoModifier);QApplication::sendEvent(&c,&event);}
struct Fixture {
    retas::Pixel source,color;
    std::shared_ptr<retas::Document> owner;
    paintman::Canvas canvas;
    int errors{};
    explicit Fixture(int mode,int depth=32):source(depth==32?retas::Pixel::rgba8(17,31,59,127):retas::Pixel{1234,2345,3456,45678}),
        color(depth==32?retas::Pixel::rgba8(201,61,91,7):retas::Pixel{54321,43210,32109,123}),
        owner(std::make_shared<retas::Document>(retas::make_document(96,96,depth))),canvas(owner){
        auto& r=*owner->data.active_plane()->raster;for(int y=0;y<96;++y)for(int x=0;x<96;++x)r.set_pixel(x,y,source);
        canvas.resize(320,320);canvas.set_view_transform(1,{});canvas.tool="LCOL";canvas.options.color=color;canvas.line_color_settings.pen_type=mode;
        canvas.error=[this](QString){++errors;};
    }
    bool changed(int x,int y)const{return owner->data.active_plane()->raster->pixel(x,y)==retas::Pixel{color.r,color.g,color.b,source.a};}
    bool unchanged(int x,int y)const{return owner->data.active_plane()->raster->pixel(x,y)==source;}
    int count()const{int n=0;for(int y=0;y<96;++y)for(int x=0;x<96;++x)n+=changed(x,y);return n;}
    void polyline(const std::vector<QPointF>& points){for(auto p:points)click(canvas,p);}
    void freehand(const std::vector<QPointF>& points){mouse(canvas,QEvent::MouseButtonPress,points.front());for(std::size_t i=1;i+1<points.size();++i)mouse(canvas,QEvent::MouseMove,points[i]);mouse(canvas,QEvent::MouseButtonRelease,points.back());}
    void seed_redo(){owner->transact("sentinel",[](retas::DocumentData& d){d.active_plane()->raster->set_pixel(0,0,retas::Pixel::rgba8(1,2,3));});owner->undo();canvas.refresh();}
};
void rectangles(){
    Fixture f(1);mouse(f.canvas,QEvent::MouseButtonPress,{40.9,40.9});mouse(f.canvas,QEvent::MouseMove,{20.2,20.2});
    check(f.count()==0&&!f.owner->can_undo(),"rectangle down/move only preview");mouse(f.canvas,QEvent::MouseButtonRelease,{20.2,20.2});
    check(f.count()==400&&f.changed(20,20)&&f.changed(39,39)&&f.unchanged(40,40),"rectangle truncates endpoints and fills reversed half-open extent");
    check(f.owner->state_generation()==1&&f.owner->can_undo(),"rectangle publishes one history transaction");f.owner->undo();check(f.count()==0&&!f.owner->can_undo()&&f.owner->can_redo(),"rectangle undo restores its whole region");f.owner->redo();check(f.count()==400,"rectangle redo restores the same extent");
    Fixture axis(1);click(axis.canvas,{30.7,40.8});check(axis.count()==1&&axis.changed(30,40),"coincident rectangle axes expand to one pixel");
    Fixture negative(1);negative.seed_redo();const auto negative_generation=negative.owner->state_generation();click(negative.canvas,{-0.2,-0.2});
    check(negative.count()==0&&negative.unchanged(0,0)&&!negative.owner->can_undo()&&negative.owner->can_redo()&&negative.owner->state_generation()==negative_generation,"negative fractional extent down floors before target truncation and clips to empty");
    Fixture offset(1,64);offset.owner->data.layers[0].common.x=10;offset.owner->data.active_plane()->common.x=5;offset.canvas.refresh();
    mouse(offset.canvas,QEvent::MouseButtonPress,{14.6,20.9});mouse(offset.canvas,QEvent::MouseButtonRelease,{18.9,22.9});
    check(offset.count()==8&&offset.changed(4,20)&&offset.changed(7,21)&&offset.unchanged(3,21)&&offset.unchanged(8,21),"rectangle truncates target-local coordinates after only the owner offset");
}
void static_polygons(){
    for(int depth:{32,64}){
        Fixture square(3,depth);square.freehand({{20,20},{40,20},{40,40},{20,40},{20,20}});
        check(square.count()==441&&square.changed(20,20)&&square.changed(40,40)&&square.unchanged(41,40),"square fills inclusive 21 by 21 extent and preserves source alpha");
        check(square.owner->state_generation()==1&&square.canvas.document_handoff_ready(),"freehand release closes and commits once");
    }
    Fixture triangle(3);triangle.freehand({{20,20},{60,20},{40,50}});
    check(triangle.changed(20,20)&&triangle.changed(60,20)&&triangle.changed(40,49)&&triangle.unchanged(40,50)&&triangle.unchanged(20,35),"triangle includes top horizontal edge and excludes isolated bottom apex");
    Fixture bow(3);bow.freehand({{20,20},{60,60},{20,60},{60,20}});
    check(bow.changed(25,25)&&bow.changed(55,25)&&bow.unchanged(24,25)&&bow.changed(40,40)&&bow.unchanged(39,40)&&bow.changed(30,50)&&bow.changed(50,50)&&bow.unchanged(29,50),"self-crossing polygon uses even-odd paired scanline spans");
    Fixture half(3);half.freehand({{1,0},{4,0},{5,2},{0,2}});
    check(half.changed(0,1)&&half.changed(4,1)&&half.unchanged(5,1)&&half.changed(5,2),"half-valued intersections round toward zero and horizontal bottom replays inclusively");
    Fixture horizontal(3);horizontal.seed_redo();const auto generation=horizontal.owner->state_generation();horizontal.freehand({{20,20},{40,20},{60,20}});
    check(horizontal.count()==0&&horizontal.owner->can_undo()&&!horizontal.owner->can_redo()&&horizontal.owner->state_generation()==generation+1,"backed all-horizontal polygon records performed history while preserving every pixel");
    horizontal.owner->undo();check(horizontal.count()==0&&horizontal.owner->can_redo(),"empty-mask performed Undo retains all pixels");horizontal.owner->redo();check(horizontal.count()==0&&!horizontal.owner->can_redo(),"empty-mask performed Redo retains all pixels");
    Fixture collinear(3);collinear.freehand({{20,20},{40,40},{60,60}});
    check(collinear.changed(40,40)&&collinear.unchanged(60,60)&&collinear.owner->can_undo(),"nonhorizontal collinear ring reaches scanline writer without geometric uniqueness gate");
}
void stored_point_lifecycle(){
    Fixture f(2);f.polyline({{20,20},{60,20},{60,60}});mouse(f.canvas,QEvent::MouseMove,{20,60});
    QEvent ungrab(QEvent::UngrabMouse);QApplication::sendEvent(&f.canvas,&ungrab);
    check(!f.canvas.document_handoff_ready()&&f.count()==0&&!f.owner->can_undo(),"polyline releases, hover and ordinary ungrab retain only preview");key(f.canvas,Qt::Key_Return);
    check(f.changed(50,30)&&f.unchanged(25,50)&&f.owner->state_generation()==1,"Enter closes stored vertices without appending hover point");
    Fixture double_click(2);double_click.polyline({{20,20},{60,20},{60,60}});mouse(double_click.canvas,QEvent::MouseButtonDblClick,{20,60});
    check(double_click.changed(50,30)&&double_click.unchanged(25,50)&&double_click.canvas.document_handoff_ready(),"active double-click finalizes without appending its position");
    Fixture duplicate(2);duplicate.seed_redo();const auto before=duplicate.owner->state_generation();click(duplicate.canvas,{20.2,20.4});click(duplicate.canvas,{20.8,20.9});key(duplicate.canvas,Qt::Key_Return);
    check(duplicate.canvas.document_handoff_ready()&&duplicate.count()==0&&duplicate.owner->can_redo()&&duplicate.owner->state_generation()==before,"insufficient Enter closes ring without changing pixels, history or redo");
    click(duplicate.canvas,{20.2,20.4});click(duplicate.canvas,{20.8,20.9});check(!duplicate.canvas.document_handoff_ready(),"same normalized last point deduplicates before near-first close");
    key(duplicate.canvas,Qt::Key_Escape);check(duplicate.canvas.document_handoff_ready()&&!duplicate.owner->can_undo()&&duplicate.owner->can_redo(),"Esc cancels the one-point ring preserving redo");
    Fixture escape(2);escape.polyline({{20,20},{60,20},{60,60},{20,60}});key(escape.canvas,Qt::Key_Escape);
    check(!escape.canvas.document_handoff_ready()&&escape.count()==0,"Esc removes one vertex while retaining polygon session");key(escape.canvas,Qt::Key_Return);
    check(escape.changed(50,30)&&escape.unchanged(25,50),"Enter after Esc uses shortened stored ring");
    Fixture free_escape(3);mouse(free_escape.canvas,QEvent::MouseButtonPress,{20,20});mouse(free_escape.canvas,QEvent::MouseMove,{60,20});mouse(free_escape.canvas,QEvent::MouseMove,{60,60});key(free_escape.canvas,Qt::Key_Escape);key(free_escape.canvas,Qt::Key_Return);
    check(free_escape.canvas.document_handoff_ready()&&!free_escape.owner->can_undo(),"freehand Esc backs up a point and insufficient Enter closes without history");
    mouse(free_escape.canvas,QEvent::MouseButtonPress,{20,20});mouse(free_escape.canvas,QEvent::MouseMove,{60,20});key(free_escape.canvas,Qt::Key_Escape);check(!free_escape.canvas.document_handoff_ready(),"freehand Esc retains remaining first vertex");key(free_escape.canvas,Qt::Key_Escape);check(free_escape.canvas.document_handoff_ready(),"freehand next Esc cancels one-point ring");
    for(double zoom:{0.5,2.0}){
        Fixture close(2);close.canvas.set_view_transform(zoom,{});close.polyline({{20,20},{70,20},{70,70}});
        const double distance=zoom==0.5?12:3;click(close.canvas,{20+distance,20});
        check(close.canvas.document_handoff_ready()&&close.owner->can_undo()&&close.unchanged(25,60),"near-first closure uses eight view pixels at both zoom levels");
    }
    Fixture far(2);far.canvas.set_view_transform(2,{});far.polyline({{20,20},{70,20},{70,70}});click(far.canvas,{25,20});
    check(!far.canvas.document_handoff_ready()&&!far.owner->can_undo(),"point beyond eight view pixels appends instead of closing");key(far.canvas,Qt::Key_Escape);key(far.canvas,Qt::Key_Return);check(far.owner->can_undo(),"removing far point leaves original ring usable");
}
void secondary_buttons_and_capture(){
    const auto right=[&](paintman::Canvas& c,QPointF point){
        const auto p=c.document_to_viewport().map(point);
        QMouseEvent down(QEvent::MouseButtonPress,p,p,p,Qt::RightButton,Qt::LeftButton|Qt::RightButton,Qt::NoModifier);QApplication::sendEvent(&c,&down);
        QMouseEvent up(QEvent::MouseButtonRelease,p,p,p,Qt::RightButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&c,&up);
    };
    for(int mode:{1,3}){
        Fixture f(mode);mouse(f.canvas,QEvent::MouseButtonPress,{20,20});mouse(f.canvas,QEvent::MouseMove,{60,20});mouse(f.canvas,QEvent::MouseMove,{60,60});if(mode==3)mouse(f.canvas,QEvent::MouseMove,{20,60});right(f.canvas,{80,80});
        check(!f.canvas.document_handoff_ready()&&!f.owner->can_undo()&&f.count()==0,"secondary input never finalizes extent and backs up a freehand ring without writing");
        mouse(f.canvas,QEvent::MouseButtonRelease,mode==1?QPointF(60,60):QPointF(40,60));
        check(f.canvas.document_handoff_ready()&&f.owner->state_generation()==1&&f.count()==(mode==1?1600:1281),"primary release alone finalizes the original geometry after secondary input");
    }
    for(int mode:{2,3}){
        Fixture one(mode);mouse(one.canvas,QEvent::MouseButtonPress,{20,20});right(one.canvas,{60,20});
        check(one.canvas.document_handoff_ready()&&!one.owner->can_undo(),"secondary down cancels one-point polygon and secondary up cannot commit");
    }
    {
        Fixture mixed(1);mouse(mixed.canvas,QEvent::MouseButtonPress,{20,20});
        const auto point=mixed.canvas.document_to_viewport().map(QPointF(40,40));
        QMouseEvent middle_down(QEvent::MouseButtonPress,point,point,point,Qt::MiddleButton,Qt::LeftButton|Qt::MiddleButton,Qt::NoModifier);
        QApplication::sendEvent(&mixed.canvas,&middle_down);
        QMouseEvent left_up(QEvent::MouseButtonRelease,point,point,point,Qt::LeftButton,Qt::MiddleButton,Qt::NoModifier);
        QApplication::sendEvent(&mixed.canvas,&left_up);
        QMouseEvent middle_up(QEvent::MouseButtonRelease,point,point,point,Qt::MiddleButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(&mixed.canvas,&middle_up);
        check(mixed.count()==400&&mixed.owner->state_generation()==1&&mixed.canvas.document_handoff_ready(),"left release and middle pan release finish independently without stranding the extent");
        click(mixed.canvas,{70,70});check(mixed.owner->state_generation()==2,"another extent starts normally after mixed-button release");
    }
    Fixture polygon(2);polygon.polyline({{20,20},{60,20},{60,60},{20,60}});right(polygon.canvas,{80,80});
    check(!polygon.canvas.document_handoff_ready()&&!polygon.owner->can_undo(),"secondary down removes last polyline point and keeps remaining session");key(polygon.canvas,Qt::Key_Return);
    check(polygon.changed(50,30)&&polygon.unchanged(25,50),"Enter after secondary backstep fills only the shortened stored ring");

    // Route native-shaped mouse events through public QWindow, so Qt must pick
    // a QWidget recipient. Direct Canvas sendEvent would not test capture.
    QWidget host;host.resize(340,220);
    auto document=std::make_shared<retas::Document>(retas::make_document(96,96));
    auto* canvas=new paintman::Canvas(document,&host);canvas->setGeometry(0,0,200,200);canvas->tool="LCOL";canvas->line_color_settings.pen_type=2;
    auto* button=new QPushButton("Capture target",&host);button->setGeometry(220,30,110,40);int clicks{};QObject::connect(button,&QPushButton::clicked,[&]{++clicks;});
    host.show();host.activateWindow();QApplication::processEvents();canvas->set_view_transform(1,{});check(host.windowHandle(),"capture fixture exposes a public QWindow event receiver");
    const auto window_mouse=[&](QEvent::Type type,QPointF point){
        const auto global=host.mapToGlobal(point.toPoint());
        QMouseEvent event(type,point,point,QPointF(global),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(host.windowHandle(),&event);
    };
    const auto button_point=QPointF(button->geometry().center());window_mouse(QEvent::MouseButtonPress,button_point);window_mouse(QEvent::MouseButtonRelease,button_point);
    check(clicks==1,"public QWindow event seam dispatches an ordinary click to sibling button");
    const auto start=canvas->document_to_viewport().map(QPointF(20,20));window_mouse(QEvent::MouseButtonPress,start);
    check(QWidget::mouseGrabber()==canvas,"polyline first down explicitly captures mouse");window_mouse(QEvent::MouseButtonRelease,start);
    check(QWidget::mouseGrabber()==canvas&&!canvas->document_handoff_ready(),"polyline capture remains across ordinary primary up");
    window_mouse(QEvent::MouseMove,button_point);window_mouse(QEvent::MouseButtonPress,button_point);window_mouse(QEvent::MouseButtonRelease,button_point);
    check(clicks==1&&QWidget::mouseGrabber()==canvas&&!canvas->document_handoff_ready(),"captured between-click polygon input routes away from sibling button through QWindow");
    key(*canvas,Qt::Key_Escape);key(*canvas,Qt::Key_Escape);
    check(canvas->document_handoff_ready()&&QWidget::mouseGrabber()!=canvas&&!document->can_undo(),"final polygon cancel releases capture without document history");
    window_mouse(QEvent::MouseButtonPress,button_point);window_mouse(QEvent::MouseButtonRelease,button_point);check(clicks==2,"sibling button receives clicks again after polygon cancel");
}
void live_polygon_mode_switch(){
    Fixture to_freehand(2);to_freehand.polyline({{20,20},{60,20},{60,60}});auto settings=to_freehand.canvas.line_color_settings;settings.pen_type=3;to_freehand.canvas.set_line_color_settings(settings);
    check(!to_freehand.canvas.document_handoff_ready()&&!to_freehand.owner->can_undo(),"polyline to freehand provider update retains active vertices without a transaction");
    mouse(to_freehand.canvas,QEvent::MouseButtonRelease,{20,60});
    check(to_freehand.count()==1681&&to_freehand.owner->state_generation()==1&&to_freehand.canvas.document_handoff_ready(),"switch to freehand retains stored ring and next release appends then finalizes");
    Fixture to_polyline(3);mouse(to_polyline.canvas,QEvent::MouseButtonPress,{20,20});mouse(to_polyline.canvas,QEvent::MouseMove,{60,20});mouse(to_polyline.canvas,QEvent::MouseMove,{60,60});settings=to_polyline.canvas.line_color_settings;settings.pen_type=2;to_polyline.canvas.set_line_color_settings(settings);
    mouse(to_polyline.canvas,QEvent::MouseButtonRelease,{20,60});
    check(!to_polyline.canvas.document_handoff_ready()&&!to_polyline.owner->can_undo(),"switch to polyline keeps sampled vertices and release remains preview only");key(to_polyline.canvas,Qt::Key_Return);
    check(to_polyline.changed(50,30)&&to_polyline.unchanged(25,50)&&to_polyline.owner->state_generation()==1,"Enter after freehand to polyline uses stored points without release tip");
    Fixture cancel(2);cancel.seed_redo();cancel.polyline({{20,20},{60,20},{60,60}});const auto generation=cancel.owner->state_generation();settings=cancel.canvas.line_color_settings;settings.pen_type=1;cancel.canvas.set_line_color_settings(settings);
    check(cancel.canvas.document_handoff_ready()&&cancel.count()==0&&!cancel.owner->can_undo()&&cancel.owner->can_redo()&&cancel.owner->state_generation()==generation,"switch from polygon to extent cancels ring without losing redo");
}
void shift_and_stale(){
    Fixture shifted(2);click(shifted.canvas,{20,20});click(shifted.canvas,{40,29},Qt::ShiftModifier);click(shifted.canvas,{60,20});key(shifted.canvas,Qt::Key_Return);
    check(shifted.changed(35,34)&&shifted.unchanged(35,35),"Shift diagonal uses truncated length over sqrt two before adding last vertex");
    for(double zoom:{1.0,0.5}){
        Fixture parity(2);parity.canvas.set_view_transform(zoom,{});click(parity.canvas,{20.8,20.9});click(parity.canvas,{40.8,26.9},Qt::ShiftModifier);click(parity.canvas,{60.8,60.9});key(parity.canvas,Qt::Key_Return);
        check(parity.changed(40,20)&&parity.changed(41,20)==(zoom==1.0)&&parity.unchanged(42,20),"polyline normalization applies odd inverse-zoom half pixel before Shift axis distance");
    }
    Fixture axis(2);click(axis.canvas,{20,20});click(axis.canvas,{40,21},Qt::ShiftModifier);click(axis.canvas,{60,20});key(axis.canvas,Qt::Key_Return);
    check(axis.count()==0&&axis.owner->can_undo(),"Shift near-axis retains axis direction and records backed horizontal performed history");
    for(int cause=0;cause<4;++cause){
        Fixture f(2);f.seed_redo();f.polyline({{20,20},{60,20},{60,60}});const auto generation=f.owner->state_generation();
        if(cause==0){QEvent e(QEvent::WindowDeactivate);QApplication::sendEvent(&f.canvas,&e);}
        else if(cause==1){f.canvas.tool="BRSH";key(f.canvas,Qt::Key_Return);}
        else if(cause==2){f.canvas.set_view_transform(2,{});key(f.canvas,Qt::Key_Return);}
        else {f.owner->transact("external",[](retas::DocumentData& d){d.active_plane()->raster->set_pixel(1,1,retas::Pixel::rgba8(3,4,5));});key(f.canvas,Qt::Key_Return);}
        check(f.canvas.document_handoff_ready()&&f.count()==0,"deactivation or stale tool/view/document safely cancels polygon");
        if(cause<3)check(f.owner->state_generation()==generation&&!f.owner->can_undo()&&f.owner->can_redo(),"cancel preserves history generation and existing redo");
        else check(f.owner->state_generation()==generation+1&&f.owner->data.active_plane()->raster->pixel(1,1)==retas::Pixel::rgba8(3,4,5),"stale polygon never overwrites the external transaction");
    }
}
}
int main(int argc,char** argv){QApplication app(argc,argv);try{rectangles();static_polygons();stored_point_lifecycle();secondary_buttons_and_capture();live_polygon_mode_switch();shift_and_stale();std::cout<<checks<<" line-color geometry checks passed\n";}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}}
