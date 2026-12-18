#include "main_window.hpp"
#include "options/select_rect_options.hpp"
#include "retas/floating.hpp"
#include "retas/raster_stroke_pixels.hpp"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QSettings>
#include <QTemporaryDir>
#include <iostream>
#include <stdexcept>
namespace {
int checks{};void check(bool v,const char* m){++checks;if(!v)throw std::runtime_error(m);}
void mouse(paintman::Canvas& c,QEvent::Type type,QPointF doc,Qt::KeyboardModifiers mods=Qt::NoModifier){const auto p=c.document_to_viewport().map(doc);QMouseEvent e(type,p,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,mods);QApplication::sendEvent(&c,&e);}
void key(paintman::Canvas& c,int k,QEvent::Type type=QEvent::KeyPress,Qt::KeyboardModifiers mods=Qt::NoModifier){QKeyEvent e(type,k,mods);QApplication::sendEvent(&c,&e);}
void drag(paintman::Canvas& c,QPointF a,QPointF b){mouse(c,QEvent::MouseButtonPress,a);mouse(c,QEvent::MouseMove,b);mouse(c,QEvent::MouseButtonRelease,b);}
void setup(paintman::Canvas& c){c.resize(260,240);c.set_view_transform(1,{});c.tool="SLRC";c.error=[](QString s){throw std::runtime_error(s.toStdString());};}
auto document(){return std::make_shared<retas::Document>(retas::make_document(40,32));}
void shapes(){
    auto d=document();paintman::Canvas c(d),peer(d);setup(c);setup(peer);const auto bytes=retas::encode_cel(d->data);
    c.select_rect_settings.hv_rate_lock=1;c.select_rect_settings.rate_width=2;c.select_rect_settings.rate_height=1;drag(c,{4,4},{20,30});
    check(d->region_selection.document_bounds()==retas::Rect{4,4,16,8},"ratio reconstructs height from width");d->undo();
    c.select_rect_settings.start_center=1;drag(c,{20,16},{26,30});check(d->region_selection.document_bounds()==retas::Rect{14,13,12,6},"center start uses the anchor and full radii");d->undo();
    c.select_rect_settings={};c.select_rect_settings.shape_type=1;drag(c,{4,4},{28,24});
    check(d->region_selection.state==retas::SelectionLayerState::Mask&&d->region_selection.contains_document(16,14)&&!d->region_selection.contains_document(4,4),"ellipse creates a real nonrectangular mask");
    check(peer.selection()==c.selection()&&!d->modified()&&retas::encode_cel(d->data)==bytes,"ellipse publishes selection history and preserves artwork");const auto ellipse=d->region_selection;d->undo();d->redo();check(d->region_selection==ellipse,"ellipse undo redo preserves immutable coverage");d->undo();
    c.select_rect_settings={};c.select_rect_settings.create_type=1;d->set_region_selection(retas::rectangle_selection({1,1,4,4}));drag(c,{20,10},{25,15});
    check(d->region_selection.contains_document(2,2)&&d->region_selection.contains_document(22,12)&&!d->region_selection.contains_document(12,6),"Add uses separated masks without filling their bbox");
}
void rotation(){
    auto d=document();paintman::Canvas c(d);setup(c);c.select_rect_settings.use_rotate=1;c.select_rect_settings.angle_lock=1;
    drag(c,{8,8},{24,16});check(!d->can_undo()&&!d->region_selection.active()&&!c.document_handoff_ready(),"extent release arms private rotation phase");
    const auto frame=c.grab().toImage();QEvent ungrab(QEvent::UngrabMouse);QApplication::sendEvent(&c,&ungrab);
    check(!c.document_handoff_ready(),"rotation retains its phase across implicit mouse ungrab");
    mouse(c,QEvent::MouseMove,{12,20});mouse(c,QEvent::MouseButtonPress,{12,20});mouse(c,QEvent::MouseButtonRelease,{12,20});
    check(c.document_handoff_ready()&&d->can_undo()&&d->region_selection.state==retas::SelectionLayerState::Mask&&d->region_selection.contains_document(16,12),"second click commits rotated mask once");
    d->undo();drag(c,{8,8},{24,16});key(c,Qt::Key_Escape);check(!d->can_undo()&&d->can_redo()&&!d->region_selection.active()&&c.document_handoff_ready(),"rotation Escape preserves redo and old selection");
    drag(c,{8,8},{24,16});d->set_region_selection(retas::rectangle_selection({1,1,2,2}));int errors{};c.error=[&](QString){++errors;};mouse(c,QEvent::MouseMove,{12,20});
    check(errors==1&&c.document_handoff_ready()&&d->region_selection.bounds==retas::Rect{1,1,2,2},"stale rotated session cannot replace newer selection");
}
void moves(){
    for(const auto* tag:{"SLRC","SLLA","SLWD","SLTR"}){
        auto d=document();paintman::Canvas c(d);setup(c);c.tool=tag;d->set_region_selection(retas::rectangle_selection({4,4,8,8}));
        c.set_selection_view_orientation(90,true,false);key(c,Qt::Key_Right);key(c,Qt::Key_Right,QEvent::KeyRelease);
        check(d->region_selection.document_bounds()==retas::Rect{4,3,8,8},"view rotation maps every shared selection arrow without zoom scaling");d->undo();check(d->region_selection.bounds==retas::Rect{4,4,8,8}&&!d->can_undo(),"oriented nudge has one selection-only history");
        c.set_selection_view_orientation(45);key(c,Qt::Key_Right);key(c,Qt::Key_Right,QEvent::KeyRelease);check(d->region_selection.document_bounds()==retas::Rect{5,3,8,8},"unit diagonal nudge applies native 1.5 boost and floor round");
    }
    auto d=document();d->data.layers[0].common.flags[2]=1;d->data.active_plane()->common.flags[2]=1;const auto ink=retas::Pixel::rgba8(12,70,140);d->data.active_plane()->raster->set_pixel(6,6,ink);
    d->set_region_selection(retas::rectangle_selection({4,4,8,8}));paintman::Canvas c(d);setup(c);c.select_rect_settings.move_image=1;drag(c,{6,6},{9,6});
    check(d->has_floating_selection()&&d->floating_selection()->delta==std::array<int,2>{3,0}&&!d->data.active_plane()->raster->pixel(6,6).a,"SLRC MoveImage provider reaches real cut and floating drag");
    d->finalize_floating_selection();check(d->data.active_plane()->raster->pixel(9,6)==ink,"SLRC floating settles into shifted pixels");d->undo();d->undo();check(d->data.active_plane()->raster->pixel(6,6)==ink,"compound floating movement restores source pixels");
}
void typed_moves(){
    for(const auto* tag:{"SLRC","SLLA","SLWD","SLTR"})for(const int depth:{1,2,8,16,24,32,64}){
        auto data=retas::make_document(40,32,depth);data.layers[0].common.flags[2]=1;data.active_plane()->common.flags[2]=1;
        auto& r=*data.active_plane()->raster;auto tile=std::make_shared<retas::Bytes>(r.tile_bytes(),depth==24?255:0);const auto p=std::size_t(6)*256+6;
        if(depth<8)(*tile)[p*depth/8]|=std::uint8_t(((1u<<depth)-1)<<(8-depth-(p*depth)%8));
        else if(depth==8)(*tile)[p]=255;
        else if(depth==16){(*tile)[p*2]=255;(*tile)[p*2+1]=64;}
        else{const auto raw=depth==24?0x123456ull:depth==32?0xff123456ull:0xffff121234345656ull;for(int i=0;i<depth/8;++i)(*tile)[p*(depth/8)+i]=std::uint8_t(raw>>(8*i));}
        r.tiles[{0,0}]=std::move(tile);const auto ink=retas::raster_stroke_surface_pixel(r,6,6);
        auto d=std::make_shared<retas::Document>(data);d->set_region_selection(retas::rectangle_selection({4,4,8,8}));paintman::Canvas c(d);setup(c);c.tool=tag;
        c.select_rect_settings.move_image=c.select_lasso_settings.move_image=c.select_wand_settings.move_image=c.select_trace_settings.move_image=1;
        drag(c,{6,6},{9,6});check(d->has_floating_selection()&&d->floating_selection()->delta==std::array<int,2>{3,0},"every selection UI MoveImage accepts each canonical depth and completes drag");
        d->finalize_floating_selection();check(retas::raster_stroke_surface_pixel(*d->data.active_plane()->raster,9,6)==ink,"every typed UI move writes the shifted image");
        d->undo();d->undo();check(retas::raster_stroke_surface_pixel(*d->data.active_plane()->raster,6,6)==ink&&!d->has_floating_selection(),"typed UI capture and materialize undo restores the image");
    }
}
void provider(const QString& dir){
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir);
    paintman::SelectRectOptions p;auto s=p.settings();s.shape_type=1;s.rate_width=2;s.rate_height=3;s.start_center=1;s.use_rotate=1;s.angle_lock=1;s.move_image=1;p.set_settings(s);
    paintman::SelectRectOptions restored;check(restored.settings()==s,"all rect provider fields round trip independently");
    p.execute_option(2503);p.execute_option(2503);p.execute_option(2503);check(p.settings().create_type==3,"native Rect shortcut reaches Intersect");
    p.execute_option(2503);check(p.settings().create_type==0,"native Rect shortcut cycles all four persisted modes");
    paintman::MainWindow w;w.show();auto* menu=w.findChild<QAction*>("SHORTCUT_TOOLOPTION_TOGGLE_ANGLELOCK");check(menu,"angle lock has production QAction");
}
}
int main(int argc,char** argv){QApplication app(argc,argv);app.setOrganizationName("PaintManRectContracts");app.setApplicationName("Ui");QTemporaryDir temp;
    try{shapes();rotation();moves();typed_moves();provider(temp.path());std::cout<<checks<<" rect UI checks passed\n";return 0;}catch(const std::exception& e){std::cerr<<"after "<<checks<<": "<<e.what()<<'\n';return 1;}}
