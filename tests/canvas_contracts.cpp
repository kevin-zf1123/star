#include "canvas/canvas.hpp"
#include "retas/numeric.hpp"
#include "panels/light_table.hpp"
#include "platform_paths.hpp"
#include <QApplication>
#include <QMouseEvent>
#include <QEventLoop>
#include <QTimer>
#include <QPaintEvent>
#include <QPointingDevice>
#include <QPointer>
#include <QRegion>
#include <QTabletEvent>
#include <QTemporaryDir>
#include <QSettings>
#include <QKeyEvent>
#include <QFocusEvent>
#include "io/image_io.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {
class TrackingCanvas final : public paintman::Canvas {
public:
    using Canvas::Canvas;
    QRegion painted;
protected:
    void paintEvent(QPaintEvent* event) override {painted+=event->region();Canvas::paintEvent(event);}
};

void mouse(paintman::Canvas& canvas,QEvent::Type type,QPointF point,Qt::KeyboardModifiers modifiers=Qt::NoModifier,
           Qt::MouseEventSource source=Qt::MouseEventNotSynthesized){
    QMouseEvent event(type,point,point,point,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,modifiers,source);
    QApplication::sendEvent(&canvas,&event);
}
void wait_events(int milliseconds){
    QEventLoop loop;
    QTimer::singleShot(milliseconds,&loop,&QEventLoop::quit);
    loop.exec();
}
void tablet(paintman::Canvas& canvas,QPointingDevice& device,QEvent::Type type,QPointF point,double pressure,Qt::KeyboardModifiers modifiers=Qt::NoModifier){
    QTabletEvent event(type,&device,point,point,pressure,0,0,0,0,0,modifiers,
        type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton,
        type==QEvent::TabletRelease?Qt::NoButton:Qt::LeftButton);
    QApplication::sendEvent(&canvas,&event);
}
int footprint(const retas::Raster& image,int left,int right){
    int count=0;for(int y=0;y<image.height;++y)for(int x=left;x<right;++x)if(image.pixel(x,y).a)++count;return count;
}
bool close(QPointF left,QPointF right,double epsilon=1e-8){
    return std::abs(left.x()-right.x())<epsilon&&std::abs(left.y()-right.y())<epsilon;
}
// A genuine held Spread Fill write supplies synchronous damage callbacks.
void live_spread(paintman::Canvas& view){
    view.resize(256,160);view.set_zoom(1);view.tool="SPFL";
    view.fill_settings.use_mm_for_tools=0;view.fill_settings.spread_fill.pen_width_px=1;
    view.fill_settings.spread_fill.effect_choice=2;view.fill_settings.undo_time_seconds=60;
}
void spread_gap(retas::Raster& raster,int x,int y){
    const auto color=retas::Pixel::rgba8(40,80,120);
    raster.set_pixel(x,y,color);raster.set_pixel(x+20,y-1,color);raster.set_pixel(x+20,y+1,color);
}
double native_zoom(double value){return std::round(std::clamp(value,0.1,10.0)*4096.0)/4096.0;}
void temporary_hand(){
    for(bool space:{false,true})for(const auto tag:{"PNCL","JINT","LVOL","LCOL","CLFL","BLUR","DUST","LYMV","SPUI","SLLA","SLTR"}){
        QSettings().setValue("PrefInfo/SpacekeyUsedHandtool",space);
        auto owner=std::make_shared<retas::Document>(retas::make_document(640,400));
        paintman::Canvas view(owner);view.resize(256,160);view.set_zoom(1);view.tool=tag;
        if(space){QKeyEvent down(QEvent::KeyPress,Qt::Key_Space,Qt::NoModifier);QApplication::sendEvent(&view,&down);}
        const auto mods=space?Qt::NoModifier:Qt::ControlModifier;
        mouse(view,QEvent::MouseButtonPress,{100,80},mods);
        mouse(view,QEvent::MouseMove,{140,90},mods);
        mouse(view,QEvent::MouseButtonRelease,{180,100},mods);
        if(view.tool!=tag||view.pan()!=QPointF(80,20)||!view.document_handoff_ready()||owner->can_undo()||owner->modified())
            throw std::runtime_error("Temporary Hand must preserve the selected tool, deliver final movement and avoid edit history");
        mouse(view,QEvent::MouseMove,{220,120});
        if(view.pan()!=QPointF(80,20))throw std::runtime_error("Released Temporary Hand must ignore further pointer movement");
        if(space){QKeyEvent up(QEvent::KeyRelease,Qt::Key_Space,Qt::NoModifier);QApplication::sendEvent(&view,&up);}
        view.tool="HAND";mouse(view,QEvent::MouseButtonPress,{100,80});mouse(view,QEvent::MouseButtonRelease,{10000,10000});
        if(view.pan()!=QPointF(192,120))throw std::runtime_error("Native Hand must clamp both scroll axes to the drawable range");
    }
    QSettings().remove("PrefInfo/SpacekeyUsedHandtool");
    {
        auto owner=std::make_shared<retas::Document>(retas::make_document(640,400));paintman::Canvas view(owner);view.resize(256,160);view.set_zoom(1);view.tool="BRSH";
        mouse(view,QEvent::MouseButtonPress,{64,64});
        QMouseEvent down(QEvent::MouseButtonPress,QPointF(100,80),QPointF(100,80),Qt::MiddleButton,Qt::LeftButton|Qt::MiddleButton,Qt::NoModifier);
        QApplication::sendEvent(&view,&down);
        QMouseEvent up(QEvent::MouseButtonRelease,QPointF(100,80),QPointF(100,80),Qt::MiddleButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(&view,&up);
        if(view.document_handoff_ready()||owner->can_undo())throw std::runtime_error("Middle Hand release must preserve a held primary Brush transaction");
        mouse(view,QEvent::MouseButtonRelease,{64,64});
        if(!view.document_handoff_ready())throw std::runtime_error("Primary Brush release must settle after concurrent middle Hand");
    }
    for(double zoom:{0.167,1.0}){
        auto small=std::make_shared<retas::Document>(retas::make_document(127,79));
        paintman::Canvas fit(small);fit.resize(256,160);fit.set_zoom(zoom);fit.tool="HAND";
        mouse(fit,QEvent::MouseButtonPress,{100,80});mouse(fit,QEvent::MouseButtonRelease,{10000,10000});
        const auto pan=fit.pan();mouse(fit,QEvent::MouseButtonPress,{100,80});mouse(fit,QEvent::MouseButtonRelease,{-10000,-10000});
        if(fit.pan()!=pan||std::abs(pan.x())>1||std::abs(pan.y())>1)throw std::runtime_error("Fitting fractional or odd-sized Hand viewport must clamp to zero scroll");
    }
    for(bool change_zoom:{false,true}){
        auto data=std::make_shared<retas::Document>(retas::make_document(640,400));paintman::Canvas held(data);held.resize(256,160);held.set_zoom(1);held.tool="HAND";
        mouse(held,QEvent::MouseButtonPress,{100,80});
        if(change_zoom)held.set_zoom(2);else held.resize(320,200);
        mouse(held,QEvent::MouseButtonRelease,{120,90});
        const QPointF expected=change_zoom?QPointF(340,210):QPointF(-12,-10);
        if(held.pan()!=expected||!held.document_handoff_ready()||data->can_undo())throw std::runtime_error("Held Hand combines captured scroll with current drawable and scale at the final sample");
    }
    for(bool shrink:{false,true}){
        auto data=std::make_shared<retas::Document>(retas::make_document(640,400));paintman::Canvas held(data);held.resize(256,160);held.set_zoom(1);held.tool="HAND";
        mouse(held,QEvent::MouseButtonPress,{100,80});if(shrink)held.set_zoom(.5);else held.resize(320,200);
        mouse(held,QEvent::MouseButtonRelease,{-1000,-1000});
        if(held.pan()!=(shrink?QPointF(-32,-20):QPointF(-160,-100)))throw std::runtime_error("Held Hand clamps its final sample against live resized or reduced-scale bounds");
    }
    {
        auto old=std::make_shared<retas::Document>(retas::make_document(640,400));paintman::Canvas rebound(old);rebound.resize(256,160);rebound.set_zoom(.5);
        rebound.set_selection_view_orientation(90,true);
        auto next=std::make_shared<retas::Document>(retas::make_document(127,79));const QPointF focus(51,29);
        auto prepared=rebound.prepare_document_view(next,focus);rebound.commit_document_view(std::move(prepared));
        if(!close(rebound.document_to_viewport().map(focus),QPointF(128,80)))throw std::runtime_error("Replacement view centers against the replacement's odd rotated bounds");
    }
    auto owner=std::make_shared<retas::Document>(retas::make_document(640,400));
    paintman::Canvas view(owner);view.resize(256,160);view.set_zoom(1);view.tool="HAND";
    bool entered=false;
    view.changed=[&]{if(!entered){entered=true;view.cancel_gesture();mouse(view,QEvent::MouseButtonPress,{100,80});}};
    mouse(view,QEvent::MouseButtonPress,{100,80});mouse(view,QEvent::MouseButtonRelease,{120,90});
    if(view.document_handoff_ready())throw std::runtime_error("Hand final callback may begin a new independent gesture");
    mouse(view,QEvent::MouseMove,{140,100});
    if(view.pan()!=QPointF(60,30))throw std::runtime_error("Hand final callback must not erase a reentered gesture");
    mouse(view,QEvent::MouseButtonRelease,{140,100});
    view.changed=[]{throw std::runtime_error("Hand final notification failure");};
    view.error=[](const QString&){};
    mouse(view,QEvent::MouseButtonPress,{100,80});mouse(view,QEvent::MouseButtonRelease,{110,90});
    if(!view.document_handoff_ready())throw std::runtime_error("Throwing Hand release notification must leave the gesture settled");
    view.changed={};view.tool="SPUI";QSettings().setValue("PrefInfo/SpacekeyUsedHandtool",true);
    QKeyEvent down(QEvent::KeyPress,Qt::Key_Space,Qt::NoModifier);QApplication::sendEvent(&view,&down);
    QFocusEvent lost(QEvent::FocusOut);QApplication::sendEvent(&view,&lost);
    const auto pan=view.pan();mouse(view,QEvent::MouseButtonPress,{100,80});mouse(view,QEvent::MouseButtonRelease,{150,100});
    if(view.pan()!=pan)throw std::runtime_error("Lost focus clears the held Space Hand modifier");
    QSettings().remove("PrefInfo/SpacekeyUsedHandtool");
}
}
int main(int argc,char** argv){
    QApplication app(argc,argv);
    try{
        temporary_hand();
        auto filled=retas::make_document(1920,1080);
        retas::fill_rectangle(*filled.active_plane()->raster,{0,0,1920,1080},retas::Pixel::rgba8(180,120,70));
        auto doc=std::make_shared<retas::Document>(std::move(filled));
        paintman::Canvas canvas(doc);canvas.resize(1280,800);canvas.set_zoom(1);canvas.tool="BRSH";
        auto before=canvas.rendered_pixels;
        auto start=std::chrono::steady_clock::now();
        mouse(canvas,QEvent::MouseButtonPress,{400,300});
        for(int i=1;i<=8;++i)mouse(canvas,QEvent::MouseMove,{400.0+i*3,300.0+i*2});
        mouse(canvas,QEvent::MouseButtonRelease,{424,316});
        auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        auto pixels=canvas.rendered_pixels-before;
        std::cout<<"filled-canvas stroke: "<<elapsed<<" ms, "<<pixels<<" composited pixels\n";
        bool local_refresh=pixels<100000;
        const auto expected=doc->data.composite_pixel(720,440);
        const auto displayed=canvas.display_cache().pixel(720,440);
        if(qRed(displayed)!=expected.r/257||qAlpha(displayed)!=expected.a/257)
            throw std::runtime_error("Incremental display cache differs from the document compositor");
        auto small=std::make_shared<retas::Document>(retas::make_document(256,128));
        paintman::Canvas pressure(small);pressure.resize(256,128);pressure.set_zoom(1);pressure.tool="BRSH";
        pressure.brush_tool_settings.width_px=24;pressure.brush_tool_settings.pressure_on=true;
        QPointingDevice pen("contract pen",1,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,
            QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
        tablet(pressure,pen,QEvent::TabletPress,{64,64},0.2);
        tablet(pressure,pen,QEvent::TabletRelease,{64,64},0);
        tablet(pressure,pen,QEvent::TabletPress,{192,64},1.0);
        tablet(pressure,pen,QEvent::TabletRelease,{192,64},0);
        auto& image=*small->data.active_plane()->raster;
        const auto light=footprint(image,0,128),heavy=footprint(image,128,256);
        std::cout<<"tablet footprint: light="<<light<<", heavy="<<heavy<<"\n";
        if(!local_refresh)throw std::runtime_error("Pointer movement recomposites the whole filled document");
        if(!(light>0&&heavy>light*3))throw std::runtime_error("Explicit Brush size-pressure setting does not respond to tablet pressure");
        for(const auto& tool:{"BRSH","PNCL"}){
            auto fixed=std::make_shared<retas::Document>(retas::make_document(256,128));
            paintman::Canvas view(fixed);view.resize(256,128);view.set_zoom(1);view.tool=tool;
            view.pressure_enabled=true;view.brush_tool_settings.pressure_on=false;
            tablet(view,pen,QEvent::TabletPress,{64,64},0.2);tablet(view,pen,QEvent::TabletRelease,{64,64},0);
            tablet(view,pen,QEvent::TabletPress,{192,64},1.0);tablet(view,pen,QEvent::TabletRelease,{192,64},0);
            const auto& raster=*fixed->data.active_plane()->raster;
            if(footprint(raster,0,128)!=footprint(raster,128,256))
                throw std::runtime_error("Disabled pressure or original Pencil behavior changed");
        }
        auto endpoint=std::make_shared<retas::Document>(retas::make_document(256,160));
        paintman::Canvas release(endpoint);release.resize(256,160);release.set_zoom(1);release.tool="BRSH";
        mouse(release,QEvent::MouseButtonPress,{64,64});mouse(release,QEvent::MouseButtonRelease,{96,64});
        if(!endpoint->data.active_plane()->raster->pixel(96,64).a)
            throw std::runtime_error("Stroke does not reach its release position when no move event arrives");
        for(int sign:{1,-1})for(const auto* tag:{"BRSH","PNCL","ABRS","ERAS","LINE","SHAP"}){
            auto shifted=std::make_shared<retas::Document>(retas::make_document(256,160));
            auto& layer=shifted->data.layers[0];layer.common.x=sign*37;layer.common.y=sign*-9;
            layer.planes[0].common.x=sign*-5;layer.planes[0].common.y=sign*17;
            const int origin_x=sign*37,origin_y=sign*-9,local_x=60-origin_x,local_y=48-origin_y;
            if(std::string_view(tag)=="ERAS"){
                // ERAS admits exactly one selected, visible, unlocked current plane.
                layer.planes[0].common.flags[2]=1;
                retas::fill_rectangle(*layer.planes[0].raster,{0,0,256,160},retas::Pixel::rgba8(180,70,30));
            }
            if(std::string_view(tag)=="LINE"||std::string_view(tag)=="SHAP")layer.common.flags[2]=layer.planes[0].common.flags[2]=1;
            const auto raster_before=*layer.planes[0].raster;
            paintman::Canvas moved(shifted);moved.resize(256,160);moved.set_view_transform(1,{});moved.tool=tag;
            moved.pressure_enabled=false;moved.options.radius=3;moved.options.color=retas::Pixel::rgba8(20,80,200);
            moved.brush_tool_settings.width_px=6;moved.airbrush_tool_settings.width_px=6;
            moved.set_selection(retas::Rect{58,46,12,12});QRect damage;QString moved_error;
            moved.error=[&](QString message){moved_error=message;};
            moved.pixels_changed=[&](QRect region){damage=damage.united(region);};
            mouse(moved,QEvent::MouseButtonPress,{60,48});mouse(moved,QEvent::MouseButtonRelease,{64,52});
            const auto& result=*shifted->data.active_plane()->raster;bool changed=false;
            for(int y=0;y<160;++y)for(int x=0;x<256;++x)if(result.pixel(x,y)!=raster_before.pixel(x,y)){
                changed=true;
                if(!retas::Rect{58-origin_x,46-origin_y,12,12}.contains(x,y)||!damage.contains(x+origin_x,y+origin_y))
                    throw std::runtime_error("Offset drawing clips in plane coordinates but publishes document damage");
            }
            if(!changed||!shifted->can_undo())throw std::runtime_error(std::string("Drawing on a moved layer must reach the visible pointer position: ")+tag+"; "+moved_error.toStdString());
            if(result.pixel(local_x,local_y)==raster_before.pixel(local_x,local_y))throw std::runtime_error("The owner origin must locate the stroke independently of stored plane position");
            shifted->undo();
            if(shifted->data.active_plane()->raster->pixel(local_x,local_y)!=raster_before.pixel(local_x,local_y)
                ||shifted->data.layers[0].common.x!=sign*37||shifted->data.active_plane()->common.x!=sign*-5)
                throw std::runtime_error("Undo offset drawing must preserve both layer and plane geometry");
            moved.refresh();
            mouse(moved,QEvent::MouseButtonPress,{60,48});moved.cancel_gesture();
            if(shifted->data.active_plane()->raster->pixel(local_x,local_y)!=raster_before.pixel(local_x,local_y)
                ||shifted->modified()||shifted->can_undo()||!shifted->can_redo())
                throw std::runtime_error("Cancelling offset drawing restores pixels and preserves the redo tail");
        }
        endpoint->undo();release.refresh();
        mouse(release,QEvent::MouseButtonPress,{64,64});mouse(release,QEvent::MouseMove,{96,64});
        release.cancel_gesture();
        if(endpoint->data.active_plane()->raster->pixel(64,64).a||qAlpha(release.display_cache().pixel(64,64)))
            throw std::runtime_error("Cancelled stroke remains in the document or display cache");

        auto pan_doc=std::make_shared<retas::Document>(retas::make_document(256,160));
        TrackingCanvas pan(pan_doc);pan.resize(256,160);pan.set_zoom(1);pan.show();QApplication::processEvents();
        pan.tool="HAND";mouse(pan,QEvent::MouseButtonPress,{100,80});mouse(pan,QEvent::MouseMove,{140,80});mouse(pan,QEvent::MouseButtonRelease,{140,80});
        QApplication::processEvents();pan.painted=QRegion();
        pan_doc->data.active_plane()->raster->set_pixel(10,10,retas::Pixel::rgba8(80,90,100));
        pan.refresh_damage(QRect(10,10,1,1));QApplication::processEvents();
        const QPoint panned_pixel=pan.document_to_viewport().map(QPointF(10,10)).toPoint();
        if(!pan.painted.contains(panned_pixel)||!qAlpha(pan.display_cache().pixel(10,10)))
            throw std::runtime_error("Damage invalidation ignores the current viewport pan");
        pan.hide();

        auto shared_data=retas::make_document(1920,1080);
        retas::fill_rectangle(*shared_data.active_plane()->raster,{0,0,1920,1080},retas::Pixel::rgba8(180,120,70));
        auto shared_doc=std::make_shared<retas::Document>(std::move(shared_data));
        paintman::Canvas primary(shared_doc),sibling(shared_doc);primary.resize(1280,800);sibling.resize(1280,800);
        primary.set_zoom(1);sibling.set_zoom(1);primary.tool="BRSH";
        primary.pixels_changed=[&](QRect damage){sibling.refresh_damage(damage);};
        const auto sibling_before=sibling.rendered_pixels;
        mouse(primary,QEvent::MouseButtonPress,{400,300});mouse(primary,QEvent::MouseMove,{430,320});mouse(primary,QEvent::MouseButtonRelease,{450,330});
        const auto sibling_pixels=sibling.rendered_pixels-sibling_before;
        if(sibling_pixels>=100000||sibling.display_cache().pixel(770,470)!=primary.display_cache().pixel(770,470))
            throw std::runtime_error("Shared-view stroke release falls back to full sibling compositing or leaves stale pixels");

        auto zoom_doc=std::make_shared<retas::Document>(retas::make_document(400,300));
        {
            auto owner=std::make_shared<retas::Document>(retas::make_document(640,400));paintman::Canvas c(owner);c.resize(256,160);c.set_view_transform(1,{});c.set_selection_view_orientation(90);c.tool="ZOOM";
            mouse(c,QEvent::MouseButtonPress,{180,110});mouse(c,QEvent::MouseButtonRelease,{180,110});const auto t=c.document_to_viewport();
            if(c.zoom()!=2||t.dx()!=424||t.dy()!=-620||t.map(QPointF(350,148))!=QPointF(128,80))throw std::runtime_error("Rotated native point Zoom must recenter with quantized forward matrix and clamped scroll376,620");
            mouse(c,QEvent::MouseButtonPress,{180,110},Qt::ControlModifier);mouse(c,QEvent::MouseMove,{200,120},Qt::ControlModifier);mouse(c,QEvent::MouseButtonRelease,{200,120},Qt::ControlModifier);
            if(c.document_to_viewport().dx()!=444||c.document_to_viewport().dy()!=-610||c.tool!="ZOOM")throw std::runtime_error("Rotated temporary Hand drag must change only raw viewport scroll");
        }
        {
            auto original_size=std::make_shared<retas::Document>(retas::make_document(2340,1654));
            paintman::Canvas c(original_size);c.resize(2340,1654);c.set_view_transform(1,{});c.tool="ZOOM";
            mouse(c,QEvent::MouseButtonPress,{722,469});mouse(c,QEvent::MouseButtonRelease,{722,469});
            if(c.zoom()!=2||c.document_to_viewport().dx()!=-274||c.document_to_viewport().dy()!=-111)
                throw std::runtime_error("Native original mouse capture: point zoom must produce scroll274,111");
            mouse(c,QEvent::MouseButtonPress,{722,469},Qt::ControlModifier);mouse(c,QEvent::MouseMove,{922,569},Qt::ControlModifier);mouse(c,QEvent::MouseButtonRelease,{922,569},Qt::ControlModifier);
            if(c.zoom()!=2||c.document_to_viewport().dx()!=-74||c.document_to_viewport().dy()!=-11||c.tool!="ZOOM")
                throw std::runtime_error("Native original mouse capture: temporary Ctrl Hand retains Zoom and produces scroll74,11");
        }
        paintman::Canvas zoom(zoom_doc);zoom.resize(400,300);zoom.set_zoom(1);zoom.tool="ZOOM";
        const auto zoom_generation=zoom_doc->state_generation();
        const auto zoom_anchor=QPointF(83,71);
        mouse(zoom,QEvent::MouseButtonPress,zoom_anchor);
        if(zoom.zoom()!=1)throw std::runtime_error("Default Zoom publishes before release");
        mouse(zoom,QEvent::MouseButtonRelease,zoom_anchor);
        if(std::abs(zoom.zoom()-2.0)>1e-12||zoom.document_to_viewport().dx()!=0||zoom.document_to_viewport().dy()!=0)
            throw std::runtime_error("Native point Zoom must recenter its anchor and clamp at the page edge");
        mouse(zoom,QEvent::MouseButtonPress,zoom_anchor,Qt::AltModifier);
        if(std::abs(zoom.zoom()-1.0)>1e-12||zoom.pan()!=QPointF{})
            throw std::runtime_error("Alt/Option Zoom must shrink once at press and clamp a fitting page");
        mouse(zoom,QEvent::MouseButtonRelease,zoom_anchor);
        if(std::abs(zoom.zoom()-1.0)>1e-12)throw std::runtime_error("Alt/Option Zoom applies twice");
        tablet(zoom,pen,QEvent::TabletPress,zoom_anchor,0.5,Qt::AltModifier);
        if(std::abs(zoom.zoom()-0.5)>1e-12)throw std::runtime_error("Tablet modifiers do not reach Zoom");
        tablet(zoom,pen,QEvent::TabletRelease,zoom_anchor,0,Qt::AltModifier);
        zoom.set_zoom(1);zoom.set_zoom_options({false,false,false});
        mouse(zoom,QEvent::MouseButtonPress,zoom_anchor);
        if(std::abs(zoom.zoom()-0.5)>1e-12)throw std::runtime_error("Zoom Mode inversion does not apply");
        mouse(zoom,QEvent::MouseButtonRelease,zoom_anchor);
        zoom.set_zoom(1);zoom.set_zoom_options({false,false,false});
        mouse(zoom,QEvent::MouseButtonPress,zoom_anchor,Qt::AltModifier);
        mouse(zoom,QEvent::MouseButtonRelease,zoom_anchor,Qt::AltModifier);
        if(std::abs(zoom.zoom()-2.0)>1e-12)throw std::runtime_error("Inverted Alt/Option Zoom does not enlarge");
        zoom.set_zoom(1.5);zoom.set_zoom_options({true,false,false});
        mouse(zoom,QEvent::MouseButtonPress,zoom_anchor);mouse(zoom,QEvent::MouseButtonRelease,zoom_anchor);
        if(std::abs(zoom.zoom()-2.0)>1e-12)throw std::runtime_error("Zoom in between native scales does not select the next scale");
        zoom.set_zoom(1.5);mouse(zoom,QEvent::MouseButtonPress,zoom_anchor,Qt::AltModifier);
        if(std::abs(zoom.zoom()-1.0)>1e-12)throw std::runtime_error("Zoom out between native scales does not select the previous scale");
        mouse(zoom,QEvent::MouseButtonRelease,zoom_anchor,Qt::AltModifier);
        zoom.set_zoom(0.1);mouse(zoom,QEvent::MouseButtonPress,zoom_anchor,Qt::AltModifier);mouse(zoom,QEvent::MouseButtonRelease,zoom_anchor,Qt::AltModifier);
        if(std::abs(zoom.zoom()-native_zoom(0.1))>1e-12)throw std::runtime_error("Zoom out crosses the native minimum");
        zoom.set_zoom(10);mouse(zoom,QEvent::MouseButtonPress,zoom_anchor);mouse(zoom,QEvent::MouseButtonRelease,zoom_anchor);
        if(std::abs(zoom.zoom()-10.0)>1e-12)throw std::runtime_error("Zoom in crosses the native point maximum");
        zoom.set_zoom(0.167);
        if(std::abs(zoom.zoom()-684.0/4096.0)>1e-12)throw std::runtime_error("Viewport scale is not quantized to native 1/4096 units");
        zoom.set_zoom(512.5/4096.0);
        if(zoom.zoom()!=512.0/4096.0)throw std::runtime_error("Native Zoom exact half tie must go toward zero");
        zoom.set_zoom(512.5004/4096.0);
        if(zoom.zoom()!=512.0/4096.0)throw std::runtime_error("Native Zoom thousandth fraction quantization is missing");
        zoom.set_zoom(512.501/4096.0);
        if(zoom.zoom()!=513.0/4096.0)throw std::runtime_error("Native Zoom above quantized half must round up");
        zoom.set_zoom(0.167);
        mouse(zoom,QEvent::MouseButtonPress,zoom_anchor);mouse(zoom,QEvent::MouseButtonRelease,zoom_anchor);
        if(std::abs(zoom.zoom()-0.25)>1e-12)throw std::runtime_error("Quantized native scale cannot advance to its next table entry");
        zoom.fit();zoom.set_zoom(1);zoom.set_zoom_options({true,true,true});
        mouse(zoom,QEvent::MouseButtonPress,{20,20});mouse(zoom,QEvent::MouseMove,{180,120});
        if(!zoom.zoom_preview_rect()||*zoom.zoom_preview_rect()!=QRectF(20,20,160,100))
            throw std::runtime_error("Zoom drag does not retain its transient normalized rectangle");
        mouse(zoom,QEvent::MouseButtonRelease,{180,120});
        if(std::abs(zoom.zoom()-2.0)>1e-12||zoom.zoom_preview_rect())
            throw std::runtime_error("Zoom rectangle does not fit and snap or does not clean its preview");
        if(!close(zoom.map_to_document({200,150}),{100,75}))
            throw std::runtime_error("Zoom rectangle does not publish its center");
        zoom.fit();zoom.set_zoom(1);zoom.set_zoom_options({true,true,false});
        mouse(zoom,QEvent::MouseButtonPress,{10,10});mouse(zoom,QEvent::MouseButtonRelease,{11,11});
        if(std::abs(zoom.zoom()-10.0)>1e-12)throw std::runtime_error("Tiny Zoom rectangle crosses the viewport maximum");
        zoom.fit();zoom.set_zoom(1);
        mouse(zoom,QEvent::MouseButtonPress,{-5000,-5000});mouse(zoom,QEvent::MouseButtonRelease,{5000,5000});
        if(std::abs(zoom.zoom()-native_zoom(0.1))>1e-12)throw std::runtime_error("Huge Zoom rectangle crosses the viewport minimum");
        zoom.fit();zoom.set_zoom(1);zoom.set_zoom_options({true,true,true});
        mouse(zoom,QEvent::MouseButtonPress,{10,10});mouse(zoom,QEvent::MouseButtonRelease,{11,11});
        if(std::abs(zoom.zoom()-10.0)>1e-12)throw std::runtime_error("Zoom Snap does not clamp to the native upper endpoint");
        zoom.fit();zoom.set_zoom(1);
        mouse(zoom,QEvent::MouseButtonPress,{-5000,-5000});mouse(zoom,QEvent::MouseButtonRelease,{5000,5000});
        if(std::abs(zoom.zoom()-native_zoom(0.1))>1e-12)throw std::runtime_error("Zoom Snap does not clamp to the native lower endpoint");
        zoom.fit();zoom.set_zoom(1);zoom.set_zoom_options({true,true,false});
        mouse(zoom,QEvent::MouseButtonPress,{20,20});mouse(zoom,QEvent::MouseButtonRelease,{143,97});
        const auto continuous=std::min(400.0/123.0,300.0/77.0);
        if(std::abs(zoom.zoom()-native_zoom(continuous))>1e-12||(retas::legacy_rt_double_to_int(zoom.map_to_document({200,150}).x())!=81||retas::legacy_rt_double_to_int(zoom.map_to_document({200,150}).y())!=58))
            throw std::runtime_error("Continuous Zoom fit is not quantized or does not use integer RCRect center semantics");
        zoom.fit();zoom.set_zoom(1);
        mouse(zoom,QEvent::MouseButtonPress,{181,121});mouse(zoom,QEvent::MouseButtonRelease,{20,20});
        if(retas::legacy_rt_double_to_int(zoom.map_to_document({200,150}).x())!=100||retas::legacy_rt_double_to_int(zoom.map_to_document({200,150}).y())!=70)
            throw std::runtime_error("Reversed odd Zoom rectangle does not use the original integer midpoint");
        zoom.resize(401,301);zoom.fit();zoom.set_zoom(1);
        const auto viewport_center_before=zoom.map_to_document({200,150});zoom.step_zoom(true);
        if(!close(zoom.map_to_document({200,150}),viewport_center_before))
            throw std::runtime_error("Menu Zoom does not anchor to the integer center of an odd viewport");
        zoom.resize(400,300);
        zoom.fit();zoom.set_zoom(1);
        tablet(zoom,pen,QEvent::TabletPress,{40.1,50.1},0.5);
        tablet(zoom,pen,QEvent::TabletMove,{40.2,50.2},0.5);
        tablet(zoom,pen,QEvent::TabletRelease,{40.2,50.2},0);
        if(std::abs(zoom.zoom()-2.0)>1e-12)throw std::runtime_error("Subpixel tablet jitter becomes a non-degenerate Zoom rectangle");
        zoom.fit();zoom.set_zoom(1);zoom.set_zoom_options({true,true,false});
        mouse(zoom,QEvent::MouseButtonPress,{40,50});mouse(zoom,QEvent::MouseMove,{160,130});zoom.cancel_gesture();
        if(zoom.zoom()!=1||zoom.zoom_preview_rect())throw std::runtime_error("Cancelled Zoom publishes deferred output or retains its preview");
        mouse(zoom,QEvent::MouseButtonPress,{40,50});
        QEvent lost_capture(QEvent::UngrabMouse);QApplication::sendEvent(&zoom,&lost_capture);
        mouse(zoom,QEvent::MouseButtonRelease,{40,50});
        if(zoom.zoom()!=1||zoom.zoom_preview_rect())throw std::runtime_error("Lost Zoom capture publishes deferred output or retains its preview");
        mouse(zoom,QEvent::MouseButtonPress,{40,50},Qt::AltModifier);
        QEvent lost_out_capture(QEvent::UngrabMouse);QApplication::sendEvent(&zoom,&lost_out_capture);
        mouse(zoom,QEvent::MouseButtonRelease,{40,50},Qt::AltModifier);
        if(std::abs(zoom.zoom()-0.5)>1e-12||zoom.zoom_preview_rect())
            throw std::runtime_error("Lost capture rolls back or repeats the immediate Zoom-out result");
        if(zoom_doc->modified()||zoom_doc->can_undo()||zoom_doc->can_redo()||zoom_doc->state_generation()!=zoom_generation)
            throw std::runtime_error("Zoom changes document dirty, history, or generation state");

        auto zoom_delete_doc=std::make_shared<retas::Document>(retas::make_document(400,300));
        auto* zoom_delete=new paintman::Canvas(zoom_delete_doc);zoom_delete->resize(400,300);zoom_delete->set_zoom(1);zoom_delete->tool="ZOOM";
        QPointer<paintman::Canvas> zoom_delete_guard(zoom_delete);
        zoom_delete->changed=[zoom_delete]{delete zoom_delete;};
        mouse(*zoom_delete,QEvent::MouseButtonPress,{80,70});mouse(*zoom_delete,QEvent::MouseButtonRelease,{80,70});
        if(zoom_delete_guard||zoom_delete_doc->modified()||zoom_delete_doc->can_undo()||zoom_delete_doc->state_generation())
            throw std::runtime_error("Deleting Canvas from deferred Zoom publication uses freed viewport state or changes the document");

        auto pressure_delete_doc=std::make_shared<retas::Document>(retas::make_document(256,160));
        auto* pressure_delete=new paintman::Canvas(pressure_delete_doc);pressure_delete->resize(256,160);pressure_delete->set_zoom(1);pressure_delete->tool="BRSH";
        QPointer<paintman::Canvas> pressure_delete_guard(pressure_delete);
        pressure_delete->pressure_changed=[pressure_delete](double){delete pressure_delete;};
        tablet(*pressure_delete,pen,QEvent::TabletPress,{64,64},0.5);
        if(pressure_delete_guard||pressure_delete_doc->modified()||pressure_delete_doc->can_undo()
            ||pressure_delete_doc->data.active_plane()->raster->pixel(64,64).a)
            throw std::runtime_error("Deleting Canvas from pressure notification continues tablet input on freed state");

        auto check_data=retas::make_document(10,2);
        auto& check_pixels=*check_data.active_plane()->raster;
        check_pixels.set_pixel(1,0,retas::Pixel::rgba8(12,34,56,255));
        check_pixels.set_pixel(2,0,retas::Pixel::rgba8(255,255,255,255));
        check_pixels.set_pixel(3,0,retas::Pixel::rgba8(12,34,56,127));
        check_pixels.set_pixel(4,0,retas::Pixel::rgba8(255,0,0,127));
        check_pixels.set_pixel(5,0,retas::Pixel::rgba8(0,255,0,255));
        check_pixels.set_pixel(6,0,retas::Pixel::rgba8(0,0,255,1));
        check_pixels.set_pixel(7,0,retas::Pixel::rgba8(255,0,0,254));
        check_pixels.set_pixel(8,0,retas::Pixel::rgba8(254,0,0,255));
        check_pixels.set_pixel(9,0,retas::Pixel::rgba8(12,34,56,1));
        auto check_doc=std::make_shared<retas::Document>(std::move(check_data));
        paintman::Canvas check(check_doc);const auto check_generation=check_doc->state_generation();
        const auto actual_before=check.display_cache().copy();check.set_color_check(true);
        if(!check.color_check()||check.display_cache()!=actual_before)
            throw std::runtime_error("Color check overwrites the true display/export cache");
        const auto& checked=check.view_cache();
        if(checked.pixel(0,0)!=qRgb(255,255,255)||checked.pixel(1,0)!=qRgb(0,0,0)
            ||checked.pixel(2,0)!=qRgb(0,0,0)||checked.pixel(3,0)!=qRgb(128,128,128)
            ||checked.pixel(4,0)!=qRgb(128,128,128)||checked.pixel(5,0)!=qRgb(0,255,0)
            ||checked.pixel(6,0)!=qRgb(254,254,254)||checked.pixel(7,0)!=qRgb(1,1,1)
            ||checked.pixel(8,0)!=qRgb(0,0,0)||checked.pixel(9,0)!=qRgb(254,254,254))
            throw std::runtime_error("Color check coverage/white/primary-color mapping changed");
        check.set_paint_check_rgb(false);
        if(check.view_cache().pixel(4,0)!=qRgb(128,128,128)||check.paint_check_rgb())
            throw std::runtime_error("PaintCheckRGB disable does not suppress primary trace colors");
        if(check_doc->modified()||check_doc->can_undo()||check_doc->state_generation()!=check_generation)
            throw std::runtime_error("Color check changes document dirty, history, or generation state");
        check.set_color_check(false);
        if(check.view_cache()!=check.display_cache())throw std::runtime_error("Leaving color check does not restore the normal view cache");

        auto binary_data=retas::make_document(4,1);binary_data.layers[0].family=0x11000800;
        binary_data.active_plane()->raster->set_pixel(0,0,retas::Pixel::rgba8(255,0,0,127));
        binary_data.active_plane()->raster->set_pixel(1,0,retas::Pixel::rgba8(20,40,60,127));
        auto binary_doc=std::make_shared<retas::Document>(std::move(binary_data));
        paintman::Canvas binary(binary_doc);binary.set_color_check(true);
        if(binary.view_cache().pixel(0,0)!=qRgb(0,0,0)||binary.view_cache().pixel(1,0)!=qRgb(0,0,0))
            throw std::runtime_error("Binary-color PaintCheckRGB layer behavior changed");

        for(const auto family:{0x10000400u,0x10010000u,0x10040000u,0x18004000u,0x40000800u,0x40020000u,0x48040800u}){
            auto layered=retas::make_document(4,1);layered.layers[0].family=0x11000800;
            layered.active_plane()->raster->set_pixel(0,0,retas::Pixel::rgba8(255,0,0));
            layered.active_plane()->raster->set_pixel(2,0,retas::Pixel::rgba8(255,128,255));
            auto helper=retas::make_document(4,1).layers.front();helper.family=family;
            helper.planes[0].raster->set_pixel(0,0,retas::Pixel::rgba8(255,128,255));
            helper.planes[0].raster->set_pixel(1,0,retas::Pixel::rgba8(40,80,120));
            layered.layers.push_back(std::move(helper));
            auto layered_doc=std::make_shared<retas::Document>(std::move(layered));
            paintman::Canvas layered_check(layered_doc);const auto normal=layered_check.display_cache().copy();
            layered_check.set_color_check(true);
            if(layered_check.view_cache().pixel(0,0)!=qRgb(255,0,0)||layered_check.view_cache().pixel(1,0)!=qRgb(255,255,255)
                ||layered_check.view_cache().pixel(2,0)!=qRgb(0,0,0)||layered_check.display_cache()!=normal
                ||layered_doc->modified()||layered_doc->can_undo()||layered_doc->state_generation())
                throw std::runtime_error("Color check must exclude helper families before compositing, without hiding the same color on paint layers");
            layered_doc->data.layers[0].planes[0].raster->set_pixel(0,0,retas::Pixel::rgba8(0,255,0));
            layered_check.refresh_damage(QRect(0,0,1,1));
            if(layered_check.view_cache().pixel(0,0)!=qRgb(0,255,0)||layered_check.display_cache().pixel(0,0)!=normal.pixel(0,0))
                throw std::runtime_error("Color check damage recomposition includes the helper overlay or misses edits beneath it");
            layered_check.set_color_check(false);
            if(layered_check.view_cache()!=layered_check.display_cache())throw std::runtime_error("Leaving filtered color check does not restore helper display");
        }
        auto mixed=retas::make_document(1,1);mixed.layers[0].family=0x11000800;
        mixed.active_plane()->raster->set_pixel(0,0,retas::Pixel::rgba8(255,0,0));
        auto mixed_top=retas::make_document(1,1).layers.front();
        mixed_top.planes[0].raster->set_pixel(0,0,retas::Pixel::rgba8(0,0,255,127));mixed.layers.push_back(std::move(mixed_top));
        auto mixed_doc=std::make_shared<retas::Document>(std::move(mixed));paintman::Canvas mixed_check(mixed_doc);mixed_check.set_color_check(true);
        if(mixed_check.view_cache().pixel(0,0)!=qRgb(0,0,0))throw std::runtime_error("Color check must map the composite color, not each plane separately");

        auto repair_doc=std::make_shared<retas::Document>(retas::make_document(256,160));
        paintman::Canvas repair(repair_doc);repair.resize(256,160);repair.set_zoom(1);repair.set_color_check(true);repair.tool="BRSH";
        repair.options.color=retas::Pixel::rgba8(40,80,120);std::vector<std::uint64_t> damage_generations;
        repair.pixels_changed=[&](QRect){damage_generations.push_back(repair_doc->state_generation());};
        mouse(repair,QEvent::MouseButtonPress,{64,64});mouse(repair,QEvent::MouseMove,{80,64});
        if(repair_doc->modified()||repair_doc->can_undo()||repair_doc->data.active_plane()->raster->pixel(64,64).a
            ||!qAlpha(repair.display_cache().pixel(64,64))||repair.view_cache().pixel(64,64)!=qRgb(0,0,0)||!damage_generations.empty())
            throw std::runtime_error("Brush color-check scratch preview changes shared document state or misses local preview");
        mouse(repair,QEvent::MouseButtonRelease,{80,64});
        if(!repair_doc->data.active_plane()->raster->pixel(64,64).a||repair.display_cache().pixel(64,64)==repair.view_cache().pixel(64,64)
            ||repair.view_cache().pixel(64,64)!=qRgb(0,0,0)||!repair_doc->can_undo()||damage_generations.size()!=1
            ||damage_generations.front()!=repair_doc->state_generation())
            throw std::runtime_error("Editing under color check does not update document and view independently");
        auto reentrant_doc=std::make_shared<retas::Document>(retas::make_document(256,160));
        // Held Spread Fill changes shared pixels before its timer/history boundary.
        spread_gap(*reentrant_doc->data.active_plane()->raster,40,40);
        const auto reentrant_baseline=*reentrant_doc->data.active_plane()->raster;
        paintman::Canvas reentrant(reentrant_doc);live_spread(reentrant);int reentrant_calls=0;
        reentrant.pixels_changed=[&](QRect){if(++reentrant_calls==1)reentrant.cancel_gesture();};
        mouse(reentrant,QEvent::MouseButtonPress,{40,40});mouse(reentrant,QEvent::MouseMove,{80,40});mouse(reentrant,QEvent::MouseButtonRelease,{80,40});
        if(reentrant_calls<2||reentrant_doc->modified()||reentrant_doc->can_undo()
            ||!reentrant_doc->data.active_plane()->raster->same_pixels(reentrant_baseline))
            throw std::runtime_error("Reentrant damage cancellation commits or corrupts the live stroke");
        auto throwing_doc=std::make_shared<retas::Document>(retas::make_document(256,160));
        paintman::Canvas throwing(throwing_doc);throwing.resize(256,160);throwing.set_zoom(1);throwing.tool="BRSH";
        throwing.pixels_changed=[&](QRect){if(throwing_doc->state_generation())throw std::runtime_error("notification failure");};
        mouse(throwing,QEvent::MouseButtonPress,{64,64});mouse(throwing,QEvent::MouseButtonRelease,{64,64});
        if(!throwing_doc->can_undo()||!throwing_doc->data.active_plane()->raster->pixel(64,64).a)
            throw std::runtime_error("Post-commit damage exception rolls back data without rolling back history");

        auto live_delete_doc=std::make_shared<retas::Document>(retas::make_document(256,160));
        spread_gap(*live_delete_doc->data.active_plane()->raster,40,40);
        const auto live_delete_baseline=*live_delete_doc->data.active_plane()->raster;
        auto* live_delete=new paintman::Canvas(live_delete_doc);live_spread(*live_delete);
        QPointer<paintman::Canvas> live_delete_guard(live_delete);
        live_delete->pixels_changed=[live_delete](QRect){delete live_delete;throw std::runtime_error("deleted live callback");};
        mouse(*live_delete,QEvent::MouseButtonPress,{40,40});mouse(*live_delete,QEvent::MouseMove,{80,40});
        // SPFL destruction settles its pending aggregate, whereas explicit
        // cancellation below rolls it back before a destruction callback.
        if(live_delete_guard||!live_delete_doc->modified()||!live_delete_doc->can_undo()
            ||live_delete_doc->data.active_plane()->raster->pixel(60,40)!=retas::Pixel::rgba8(40,80,120))
            throw std::runtime_error("Deleting Canvas from live Spread damage loses its settled transaction");
        live_delete_doc->undo();
        if(live_delete_doc->modified()||live_delete_doc->can_undo()||!live_delete_doc->can_redo()
            ||!live_delete_doc->data.active_plane()->raster->same_pixels(live_delete_baseline))
            throw std::runtime_error("Live Spread destruction does not preserve exactly one complete undo baseline");

        auto committed_delete_doc=std::make_shared<retas::Document>(retas::make_document(256,160));
        auto* committed_delete=new paintman::Canvas(committed_delete_doc);committed_delete->resize(256,160);committed_delete->set_zoom(1);committed_delete->tool="BRSH";
        QPointer<paintman::Canvas> committed_delete_guard(committed_delete);
        committed_delete->pixels_changed=[committed_delete,committed_delete_doc](QRect){
            if(committed_delete_doc->state_generation()){delete committed_delete;throw std::runtime_error("deleted committed callback");}
        };
        mouse(*committed_delete,QEvent::MouseButtonPress,{64,64});
        mouse(*committed_delete,QEvent::MouseButtonRelease,{64,64});
        if(committed_delete_guard||!committed_delete_doc->modified()||!committed_delete_doc->can_undo()
            ||!committed_delete_doc->data.active_plane()->raster->pixel(64,64).a)
            throw std::runtime_error("Deleting Canvas from committed damage corrupts its completed transaction");

        auto cancel_delete_doc=std::make_shared<retas::Document>(retas::make_document(256,160));
        spread_gap(*cancel_delete_doc->data.active_plane()->raster,40,40);
        const auto cancel_delete_baseline=*cancel_delete_doc->data.active_plane()->raster;
        auto* cancel_delete=new paintman::Canvas(cancel_delete_doc);live_spread(*cancel_delete);
        QPointer<paintman::Canvas> cancel_delete_guard(cancel_delete);int cancel_delete_calls=0;
        cancel_delete->pixels_changed=[cancel_delete,&cancel_delete_calls](QRect){
            if(++cancel_delete_calls==2){delete cancel_delete;throw std::runtime_error("deleted cancel callback");}
        };
        mouse(*cancel_delete,QEvent::MouseButtonPress,{40,40});mouse(*cancel_delete,QEvent::MouseMove,{80,40});cancel_delete->cancel_gesture();
        if(cancel_delete_guard||cancel_delete_doc->modified()||cancel_delete_doc->can_undo()
            ||!cancel_delete_doc->data.active_plane()->raster->same_pixels(cancel_delete_baseline))
            throw std::runtime_error("Deleting Canvas from cancel damage leaves data or uses freed callback state");

        repair_doc->undo();repair.refresh();
        if(repair.view_cache().pixel(64,64)!=qRgb(255,255,255))throw std::runtime_error("Color check does not refresh after Undo");
        auto cancel_doc=std::make_shared<retas::Document>(retas::make_document(256,160));
        paintman::Canvas cancel_check(cancel_doc);cancel_check.resize(256,160);cancel_check.set_zoom(1);cancel_check.set_color_check(true);cancel_check.tool="BRSH";
        int cancel_damage=0;cancel_check.pixels_changed=[&](QRect){++cancel_damage;};
        mouse(cancel_check,QEvent::MouseButtonPress,{64,64});mouse(cancel_check,QEvent::MouseMove,{96,64});
        if(cancel_doc->modified()||cancel_doc->can_undo()||cancel_doc->data.active_plane()->raster->pixel(64,64).a
            ||cancel_check.view_cache().pixel(64,64)!=qRgb(0,0,0)||cancel_damage)
            throw std::runtime_error("Brush scratch preview is missing or publishes shared damage before commit");
        cancel_check.cancel_gesture();
        if(cancel_doc->modified()||cancel_doc->can_undo()||cancel_doc->data.active_plane()->raster->pixel(64,64).a
            ||cancel_check.view_cache().pixel(64,64)!=qRgb(255,255,255)||cancel_damage)
            throw std::runtime_error("Cancelled color-check scratch leaves pixels/history/cache or publishes shared damage");
        auto proximity_doc=std::make_shared<retas::Document>(retas::make_document(256,160));
        paintman::Canvas proximity(proximity_doc);proximity.resize(256,160);proximity.set_zoom(1);proximity.tool="BRSH";
        tablet(proximity,pen,QEvent::TabletPress,{64,64},0.5);
        QEvent leave_proximity(QEvent::TabletLeaveProximity);QApplication::sendEvent(&app,&leave_proximity);
        if(proximity_doc->data.active_plane()->raster->pixel(64,64).a||proximity_doc->can_undo())
            throw std::runtime_error("Tablet proximity loss does not cancel and restore the live stroke");
        mouse(proximity,QEvent::MouseButtonPress,{96,64},Qt::NoModifier,Qt::MouseEventSynthesizedByQt);
        mouse(proximity,QEvent::MouseButtonRelease,{96,64},Qt::NoModifier,Qt::MouseEventSynthesizedByQt);
        if(!proximity_doc->data.active_plane()->raster->pixel(96,64).a||!proximity_doc->can_undo())
            throw std::runtime_error("Tablet proximity loss keeps suppressing subsequent synthesized mouse input");

        auto pick_data=retas::make_document(256,160);pick_data.active_plane()->raster->set_pixel(40,40,retas::Pixel::rgba8(17,31,47));
        auto pick_doc=std::make_shared<retas::Document>(std::move(pick_data));
        paintman::Canvas picker(pick_doc);picker.resize(256,160);picker.set_zoom(1);picker.tool="BKT ";
        std::optional<retas::Pixel> picked;picker.color_picked=[&](retas::Pixel color){picked=color;};
        mouse(picker,QEvent::MouseButtonPress,{40,40},Qt::AltModifier);mouse(picker,QEvent::MouseButtonRelease,{40,40},Qt::AltModifier);
        if(!picked||*picked!=retas::Pixel::rgba8(17,31,47)||pick_doc->modified()||pick_doc->can_undo())
            throw std::runtime_error("Alt/Option Bucket does not temporarily pick without editing");
        pick_doc->data.active_plane()->family=0x11110002;pick_doc->data.unrestored_external_content=true;
        const auto light_color=retas::Pixel::rgba8(101,121,141);picker.light_table_color_at=[&](QPointF){return light_color;};picked.reset();
        mouse(picker,QEvent::MouseButtonPress,{40,40},Qt::ShiftModifier|Qt::AltModifier);
        mouse(picker,QEvent::MouseButtonRelease,{40,40},Qt::ShiftModifier|Qt::AltModifier);
        if(!picked||*picked!=light_color||pick_doc->modified()||pick_doc->can_undo())
            throw std::runtime_error("Shift+Alt/Option Bucket does not sample Light Table before edit-target admission");

        auto shifted_doc=std::make_shared<retas::Document>(retas::make_document(256,160));
        paintman::Canvas shifted(shifted_doc);shifted.resize(256,160);shifted.set_zoom(1);shifted.tool="BKT ";
        shifted.options.color=retas::Pixel::rgba8(80,90,100);
        shifted.fill_settings.active_bucket().include.mode=static_cast<retas::IncludeFillMode>(99);
        mouse(shifted,QEvent::MouseButtonPress,{64,64},Qt::ShiftModifier);mouse(shifted,QEvent::MouseButtonRelease,{64,64},Qt::ShiftModifier);
        if(!shifted_doc->can_undo()||!shifted_doc->data.active_plane()->raster->pixel(64,64).a
            ||static_cast<std::int32_t>(shifted.fill_settings.active_bucket().include.mode)!=99)
            throw std::runtime_error("Shift Bucket does not temporarily disable IncludeFill without changing its preset");
        auto throwing_fill_doc=std::make_shared<retas::Document>(retas::make_document(256,160));
        paintman::Canvas throwing_fill(throwing_fill_doc);throwing_fill.resize(256,160);throwing_fill.set_zoom(1);throwing_fill.tool="BKT ";
        throwing_fill.options.color=retas::Pixel::rgba8(30,60,90);throwing_fill.pixels_changed=[](QRect){throw std::runtime_error("notification failure");};
        mouse(throwing_fill,QEvent::MouseButtonPress,{64,64});mouse(throwing_fill,QEvent::MouseButtonRelease,{64,64});
        if(!throwing_fill_doc->can_undo()||!throwing_fill_doc->data.active_plane()->raster->pixel(64,64).a)
            throw std::runtime_error("Bucket notification exception rolls back data without rolling back history");

        auto fill_delete_doc=std::make_shared<retas::Document>(retas::make_document(256,160));
        auto* fill_delete=new paintman::Canvas(fill_delete_doc);fill_delete->resize(256,160);fill_delete->set_zoom(1);fill_delete->tool="BKT ";
        fill_delete->options.color=retas::Pixel::rgba8(30,60,90);QPointer<paintman::Canvas> fill_delete_guard(fill_delete);
        fill_delete->pixels_changed=[fill_delete](QRect){delete fill_delete;throw std::runtime_error("deleted fill callback");};
        mouse(*fill_delete,QEvent::MouseButtonPress,{64,64});
        if(fill_delete_guard||!fill_delete_doc->can_undo()||!fill_delete_doc->data.active_plane()->raster->pixel(64,64).a)
            throw std::runtime_error("Deleting Canvas from Bucket damage corrupts its completed transaction");

        retas::Raster light_color_reference(256,160,32,144);const auto referenced_color=retas::Pixel::rgba8(130,70,40);
        light_color_reference.set_pixel(64,64,referenced_color);
        auto light_color_doc=std::make_shared<retas::Document>(retas::make_document(256,160));
        paintman::Canvas light_color_fill(light_color_doc);light_color_fill.resize(256,160);light_color_fill.set_zoom(1);light_color_fill.tool="BKT ";
        light_color_fill.fill_settings.active_bucket().use_light_color=1;
        light_color_fill.fill_references=[&]{retas::FillReferences references;references.light_color=retas::FillReference{&light_color_reference};return references;};
        mouse(light_color_fill,QEvent::MouseButtonPress,{64,64});mouse(light_color_fill,QEvent::MouseButtonRelease,{64,64});
        if(light_color_doc->data.active_plane()->raster->pixel(64,64)!=referenced_color)
            throw std::runtime_error("Bucket does not pass aligned Light Table color references to the fill kernel");

        retas::Raster light_line_reference(256,160,32,144);
        for(int y=0;y<160;++y)light_line_reference.set_pixel(128,y,retas::Pixel::rgba8(0,0,0));
        auto light_line_doc=std::make_shared<retas::Document>(retas::make_document(256,160));
        paintman::Canvas light_line_fill(light_line_doc);light_line_fill.resize(256,160);light_line_fill.set_zoom(1);light_line_fill.tool="BKT ";
        light_line_fill.options.color=retas::Pixel::rgba8(150,80,30);light_line_fill.fill_settings.active_bucket().use_light_line=1;
        light_line_fill.fill_references=[&]{retas::FillReferences references;references.light_line=retas::FillReference{&light_line_reference};return references;};
        mouse(light_line_fill,QEvent::MouseButtonPress,{64,64});mouse(light_line_fill,QEvent::MouseButtonRelease,{64,64});
        if(!light_line_doc->data.active_plane()->raster->pixel(64,64).a||light_line_doc->data.active_plane()->raster->pixel(192,64).a)
            throw std::runtime_error("Bucket ignores aligned Light Table line boundaries");

        auto local_data=retas::make_document(256,160);local_data.layers[0].common.x=20;
        auto& local_plane=*local_data.active_plane();local_plane.common.x=10;local_plane.common.width=20;local_plane.common.height=20;
        local_plane.raster=retas::Raster(20,20,32,144);
        auto local_doc=std::make_shared<retas::Document>(std::move(local_data));
        paintman::Canvas local(local_doc);local.resize(256,160);local.set_zoom(1);local.tool="BKT ";local.options.color=retas::Pixel::rgba8(120,100,80);
        local.set_selection(retas::Rect{32,2,4,4});QRect local_damage;local.pixels_changed=[&](QRect damage){local_damage=damage;};
        mouse(local,QEvent::MouseButtonPress,{33,3});mouse(local,QEvent::MouseButtonRelease,{33,3});
        if(!local_doc->data.active_plane()->raster->pixel(13,3).a||local_doc->data.active_plane()->raster->pixel(3,3).a
            ||local_damage!=QRect(32,2,4,4)||!local_doc->can_undo())
            throw std::runtime_error("Bucket does not translate document seed, selection, and damage to the active plane");

        auto line_data=retas::make_document(256,160);line_data.active_plane()->family=0x11110002;
        auto line_doc=std::make_shared<retas::Document>(std::move(line_data));
        paintman::Canvas line(line_doc);line.resize(256,160);line.set_zoom(1);line.tool="BKT ";bool line_error=false;line.error=[&](QString){line_error=true;};
        mouse(line,QEvent::MouseButtonPress,{64,64});mouse(line,QEvent::MouseButtonRelease,{64,64});
        if(!line_error||line_doc->modified()||line_doc->can_undo()||line_doc->data.active_plane()->raster->pixel(64,64).a)
            throw std::runtime_error("Bucket mutates a protected main/trace line plane");

        const auto green=retas::Pixel::rgba8(20,180,60);
        const auto red=retas::Pixel::rgba8(220,30,40);
        auto close_data=retas::make_document(256,160);
        auto& close_raster=*close_data.active_plane()->raster;
        for(int coordinate=40;coordinate<=80;++coordinate){
            close_raster.set_pixel(coordinate,40,green);close_raster.set_pixel(coordinate,80,green);
            close_raster.set_pixel(40,coordinate,green);close_raster.set_pixel(80,coordinate,green);
        }
        auto close_doc=std::make_shared<retas::Document>(std::move(close_data));
        paintman::Canvas close_fill(close_doc);close_fill.resize(256,160);close_fill.set_zoom(1);close_fill.tool="CLFL";
        close_fill.options.color=red;close_fill.fill_settings.close_fill.pen_type=1;
        close_fill.fill_settings.close_fill.include.mode=static_cast<retas::IncludeFillMode>(99);
        std::vector<std::uint64_t> close_generations;QRect close_damage;
        close_fill.pixels_changed=[&](QRect damage){close_damage=damage;close_generations.push_back(close_doc->state_generation());};
        mouse(close_fill,QEvent::MouseButtonPress,{40,40},Qt::ShiftModifier);
        if(close_doc->modified()||close_doc->can_undo()||close_doc->data.active_plane()->raster->pixel(60,60).a)
            throw std::runtime_error("CLFL rectangle changes pixels or history before release");
        // CFilterTool's rectangle is half-open: include the boundary at 80
        // by extending the release endpoint to 81.
        mouse(close_fill,QEvent::MouseButtonRelease,{81,81},Qt::ShiftModifier);
        if(close_doc->data.active_plane()->raster->pixel(60,60)!=red
            ||close_doc->data.active_plane()->raster->pixel(40,60)!=green||!close_doc->can_undo()
            ||close_generations.size()!=1||close_generations.front()!=close_doc->state_generation()
            ||!close_damage.contains(60,60)
            ||static_cast<std::int32_t>(close_fill.fill_settings.close_fill.include.mode)!=99)
            throw std::runtime_error("CLFL rectangle/Shift transaction does not preserve boundary, preset, damage, or commit ordering");
        close_doc->undo();close_fill.refresh();
        if(close_doc->can_undo()||!close_doc->can_redo()||close_doc->data.active_plane()->raster->pixel(60,60).a
            ||close_doc->data.active_plane()->raster->pixel(40,60)!=green)
            throw std::runtime_error("CLFL does not create exactly one reversible transaction");

        auto close_pressure_data=retas::make_document(256,160);
        auto& pressure_target=*close_pressure_data.active_plane()->raster;
        for(const int center:{64,192})for(const int radius:{2,10})for(int delta=-radius;delta<=radius;++delta){
            pressure_target.set_pixel(center+delta,64-radius,green);pressure_target.set_pixel(center+delta,64+radius,green);
            pressure_target.set_pixel(center-radius,64+delta,green);pressure_target.set_pixel(center+radius,64+delta,green);
        }
        auto close_pressure_doc=std::make_shared<retas::Document>(std::move(close_pressure_data));
        paintman::Canvas close_pressure(close_pressure_doc);close_pressure.resize(256,160);close_pressure.set_zoom(1);close_pressure.tool="CLFL";
        close_pressure.options.color=red;close_pressure.fill_settings.close_fill.pen_type=0;
        close_pressure.fill_settings.close_fill.include.mode=retas::IncludeFillMode::None;
        close_pressure.fill_settings.close_fill.pen_width_px=30;close_pressure.fill_settings.close_fill.pressure_on=1;
        tablet(close_pressure,pen,QEvent::TabletPress,{64,64},0.2);tablet(close_pressure,pen,QEvent::TabletRelease,{64,64},0);
        tablet(close_pressure,pen,QEvent::TabletPress,{192,64},1.0);tablet(close_pressure,pen,QEvent::TabletRelease,{192,64},0);
        const auto& close_pressure_raster=*close_pressure_doc->data.active_plane()->raster;
        const auto count_red=[&](int left,int right){
            int count=0;for(int y=0;y<close_pressure_raster.height;++y)for(int x=left;x<right;++x)
                if(close_pressure_raster.pixel(x,y)==red)++count;
            return count;
        };
        const auto close_light=count_red(0,128),close_heavy=count_red(128,256);
        std::cout<<"CLFL pressure footprint: light="<<close_light<<", heavy="<<close_heavy<<"\n";
        if(!(close_light>0&&close_heavy>close_light*4))
            throw std::runtime_error("CLFL freehand request mask ignores captured tablet pressure");

        auto close_cancel_doc=std::make_shared<retas::Document>(retas::make_document(256,160));
        paintman::Canvas close_cancel(close_cancel_doc);close_cancel.resize(256,160);close_cancel.set_zoom(1);close_cancel.tool="CLFL";
        close_cancel.options.color=red;close_cancel.fill_settings.close_fill.pen_type=0;
        mouse(close_cancel,QEvent::MouseButtonPress,{40,40});mouse(close_cancel,QEvent::MouseMove,{80,40});close_cancel.cancel_gesture();
        if(close_cancel_doc->modified()||close_cancel_doc->can_undo()||footprint(*close_cancel_doc->data.active_plane()->raster,0,256))
            throw std::runtime_error("Cancelled CLFL preview changes pixels or history");
        bool multipoint_error=false;close_cancel.error=[&](QString){multipoint_error=true;};
        close_cancel.fill_settings.close_fill.pen_type=2;mouse(close_cancel,QEvent::MouseButtonPress,{40,40});
        if(multipoint_error||close_cancel_doc->modified()||close_cancel_doc->can_undo()||close_cancel.document_handoff_ready())
            throw std::runtime_error("CLFL multi-point down must retain only a pending preview");
        close_cancel.cancel_gesture();

        auto spread_fixture=[&]{
            auto data=retas::make_document(256,160);auto& raster=*data.active_plane()->raster;
            raster.set_pixel(40,40,green);raster.set_pixel(60,39,green);raster.set_pixel(60,41,green);
            return std::make_shared<retas::Document>(std::move(data));
        };
        auto spread_doc=spread_fixture();
        paintman::Canvas spread(spread_doc);spread.resize(256,160);spread.set_zoom(1);spread.tool="SPFL";
        spread.fill_settings.spread_fill.pen_width_px=1;spread.fill_settings.spread_fill.effect_choice=2;
        spread.options.color=red;std::vector<std::uint64_t> spread_generations;
        spread.pixels_changed=[&](QRect){spread_generations.push_back(spread_doc->state_generation());};
        mouse(spread,QEvent::MouseButtonPress,{40,40});mouse(spread,QEvent::MouseMove,{80,40});
        if(spread_doc->data.active_plane()->raster->pixel(60,40)!=green||spread_doc->can_undo()
            ||spread_doc->state_generation()!=0||spread_generations!=std::vector<std::uint64_t>{0})
            throw std::runtime_error("SPFL does not apply the press-sampled color live before delayed history");
        mouse(spread,QEvent::MouseButtonRelease,{80,40});
        if(spread_doc->can_undo()||spread_doc->state_generation()!=0)
            throw std::runtime_error("SPFL publishes history synchronously on pointer release");
        wait_events(260);
        if(!spread_doc->can_undo()||spread_doc->state_generation()!=1
            ||spread_generations!=std::vector<std::uint64_t>({0,1}))
            throw std::runtime_error("SPFL timer does not publish one post-commit aggregated damage notification");
        spread_doc->undo();spread.refresh();
        if(spread_doc->data.active_plane()->raster->pixel(60,40).a)
            throw std::runtime_error("SPFL delayed transaction cannot restore its live writes");

        auto spread_cancel_doc=spread_fixture();
        paintman::Canvas spread_cancel(spread_cancel_doc);spread_cancel.resize(256,160);spread_cancel.set_zoom(1);spread_cancel.tool="SPFL";
        spread_cancel.fill_settings.spread_fill.pen_width_px=1;spread_cancel.fill_settings.spread_fill.effect_choice=2;
        mouse(spread_cancel,QEvent::MouseButtonPress,{40,40});mouse(spread_cancel,QEvent::MouseMove,{80,40});spread_cancel.cancel_gesture();
        QApplication::processEvents();
        if(spread_cancel_doc->data.active_plane()->raster->pixel(60,40).a||spread_cancel_doc->can_undo()
            ||spread_cancel_doc->modified()||spread_cancel_doc->state_generation())
            throw std::runtime_error("Cancelling an active SPFL gesture does not atomically restore live output");

        auto empty_spread_doc=spread_fixture();
        paintman::Canvas empty_spread(empty_spread_doc);empty_spread.resize(256,160);empty_spread.set_zoom(1);empty_spread.tool="SPFL";
        empty_spread.fill_settings.spread_fill.pen_width_px=1;
        mouse(empty_spread,QEvent::MouseButtonPress,{40,40});mouse(empty_spread,QEvent::MouseButtonRelease,{80,40});QApplication::processEvents();
        if(empty_spread_doc->data.active_plane()->raster->pixel(60,40).a||empty_spread_doc->can_undo())
            throw std::runtime_error("SPFL release invents a move segment or a no-op history record");

        auto anchor_fixture=[&]{
            auto data=retas::make_document(256,160);auto& raster=*data.active_plane()->raster;
            raster.set_pixel(40,40,green);raster.set_pixel(80,59,green);raster.set_pixel(80,61,green);
            return std::make_shared<retas::Document>(std::move(data));
        };
        auto moving_anchor_doc=anchor_fixture(),fixed_anchor_doc=anchor_fixture();
        paintman::Canvas moving_anchor(moving_anchor_doc),fixed_anchor(fixed_anchor_doc);
        for(auto* view:{&moving_anchor,&fixed_anchor}){
            view->resize(256,160);view->set_zoom(1);view->tool="SPFL";
            view->fill_settings.spread_fill.pen_width_px=1;view->fill_settings.spread_fill.effect_choice=2;
        }
        fixed_anchor.fill_settings.spread_fill.drag_closed_area=1;
        for(auto* view:{&moving_anchor,&fixed_anchor}){
            mouse(*view,QEvent::MouseButtonPress,{40,40});mouse(*view,QEvent::MouseMove,{80,40});mouse(*view,QEvent::MouseMove,{80,80});
            mouse(*view,QEvent::MouseButtonRelease,{80,80});
        }
        QApplication::processEvents();
        if(moving_anchor_doc->data.active_plane()->raster->pixel(80,60)!=green
            ||fixed_anchor_doc->data.active_plane()->raster->pixel(80,60).a)
            throw std::runtime_error("SPFL DragClosedArea does not switch between advancing and press-fixed anchors");

        {
            // Synthetic topology fixtures isolate native delayed-history ordering;
            // they do not claim native thick-segment edge pixel parity.
            auto two_spread_gaps=[&]{
                auto result=spread_fixture();
                result->data.active_plane()->raster->set_pixel(100,39,green);
                result->data.active_plane()->raster->set_pixel(100,41,green);
                return result;
            };
            auto configure_spread=[](paintman::Canvas& view){
                view.resize(256,160);view.set_zoom(1);view.tool="SPFL";
                view.fill_settings.spread_fill.pen_width_px=1;
                view.fill_settings.spread_fill.effect_choice=2;
            };
            auto held_doc=two_spread_gaps();paintman::Canvas held(held_doc);configure_spread(held);
            if(held.fill_settings.undo_time_seconds!=0.2)throw std::runtime_error("UndoTime default is not 0.2 seconds");
            mouse(held,QEvent::MouseButtonPress,{40,40});mouse(held,QEvent::MouseMove,{80,40});
            wait_events(260);
            if(held_doc->state_generation()!=1)throw std::runtime_error("SPFL timer cannot commit while pointer is held");
            held.options.color=red;held.fill_settings.spread_fill.effect_choice=1;
            mouse(held,QEvent::MouseMove,{120,40});
            if(held_doc->data.active_plane()->raster->pixel(100,40)!=green)
                throw std::runtime_error("Held SPFL loses its locked sample/options or generation after commit");
            wait_events(260);mouse(held,QEvent::MouseButtonRelease,{120,40});
            if(held_doc->state_generation()!=2)throw std::runtime_error("Held SPFL does not create the next delayed aggregate");
            held_doc->undo();
            if(held_doc->data.active_plane()->raster->pixel(100,40).a||held_doc->data.active_plane()->raster->pixel(60,40)!=green)
                throw std::runtime_error("SPFL second aggregate baseline includes the wrong prefix");
            held_doc->undo();
            if(held_doc->data.active_plane()->raster->pixel(60,40).a)throw std::runtime_error("SPFL first aggregate cannot undo");

            auto merged_doc=two_spread_gaps();paintman::Canvas merged(merged_doc);configure_spread(merged);
            mouse(merged,QEvent::MouseButtonPress,{40,40});mouse(merged,QEvent::MouseMove,{80,40});
            mouse(merged,QEvent::MouseButtonRelease,{80,40});
            mouse(merged,QEvent::MouseButtonPress,{60,40});mouse(merged,QEvent::MouseMove,{120,40});
            mouse(merged,QEvent::MouseButtonRelease,{120,40});wait_events(260);
            if(merged_doc->state_generation()!=1)throw std::runtime_error("SPFL does not coalesce successive gestures before timeout");
            merged_doc->undo();
            if(merged_doc->can_undo()||merged_doc->data.active_plane()->raster->pixel(60,40).a||merged_doc->data.active_plane()->raster->pixel(100,40).a)
                throw std::runtime_error("Merged SPFL gestures have separate or incorrect undo baselines");

            auto restart_doc=two_spread_gaps();paintman::Canvas restart(restart_doc);configure_spread(restart);
            mouse(restart,QEvent::MouseButtonPress,{40,40});mouse(restart,QEvent::MouseMove,{80,40});
            wait_events(120);mouse(restart,QEvent::MouseMove,{120,40});wait_events(120);
            if(restart_doc->can_undo())throw std::runtime_error("Successful SPFL move does not restart its delay");
            mouse(restart,QEvent::MouseMove,{120,40}); // equal anchor must not restart
            wait_events(120);
            if(!restart_doc->can_undo())throw std::runtime_error("Equal-anchor SPFL move restarts its delay");
            mouse(restart,QEvent::MouseButtonRelease,{120,40});

            auto stopped_doc=spread_fixture();paintman::Canvas stopped(stopped_doc);configure_spread(stopped);
            mouse(stopped,QEvent::MouseButtonPress,{40,40});mouse(stopped,QEvent::MouseMove,{80,40});
            mouse(stopped,QEvent::MouseButtonRelease,{80,40});
            mouse(stopped,QEvent::MouseButtonPress,{40,40});mouse(stopped,QEvent::MouseButtonRelease,{40,40});
            wait_events(260);
            if(stopped_doc->can_undo())throw std::runtime_error("No-change second SPFL gesture rearms timer on release");
            stopped.cancel_gesture();
            if(!stopped_doc->can_undo())throw std::runtime_error("Lifecycle flush loses pending SPFL after no-change gesture");

            auto invalid_doc=spread_fixture();paintman::Canvas invalid(invalid_doc);configure_spread(invalid);
            mouse(invalid,QEvent::MouseButtonPress,{40,40});mouse(invalid,QEvent::MouseMove,{80,40});
            mouse(invalid,QEvent::MouseButtonRelease,{80,40});
            mouse(invalid,QEvent::MouseButtonPress,{200,100});
            QApplication::processEvents();
            if(invalid_doc->can_undo())throw std::runtime_error("Invalid SPFL press forces an early pending commit");
            wait_events(260);
            if(!invalid_doc->can_undo())throw std::runtime_error("Invalid SPFL press cancels pending timer");

            auto suffix_doc=two_spread_gaps();paintman::Canvas suffix(suffix_doc);configure_spread(suffix);
            mouse(suffix,QEvent::MouseButtonPress,{40,40});mouse(suffix,QEvent::MouseMove,{80,40});wait_events(260);
            mouse(suffix,QEvent::MouseMove,{120,40});suffix.cancel_gesture();wait_events(260);
            if(suffix_doc->state_generation()!=1||suffix_doc->data.active_plane()->raster->pixel(60,40)!=green
                ||suffix_doc->data.active_plane()->raster->pixel(100,40).a)
                throw std::runtime_error("SPFL cancellation rolls back committed prefix or keeps uncommitted suffix");

            auto original_doc=spread_fixture(),replacement_doc=spread_fixture();
            replacement_doc->data.active_plane()->raster->set_pixel(150,100,red);
            paintman::Canvas swapped(original_doc);configure_spread(swapped);
            swapped.pixels_changed=[&](QRect){swapped.document=replacement_doc;};
            mouse(swapped,QEvent::MouseButtonPress,{40,40});mouse(swapped,QEvent::MouseMove,{80,40});wait_events(260);
            if(replacement_doc->can_undo()||replacement_doc->data.active_plane()->raster->pixel(150,100)!=red
                ||replacement_doc->data.active_plane()->raster->pixel(60,40).a||original_doc->data.active_plane()->raster->pixel(60,40).a)
                throw std::runtime_error("SPFL confuses document identity with generation or leaves old untracked output");

            auto callback_doc=spread_fixture();paintman::Canvas callback_cancel(callback_doc);configure_spread(callback_cancel);
            callback_cancel.pixels_changed=[&](QRect){callback_cancel.pixels_changed={};callback_cancel.cancel_gesture();};
            mouse(callback_cancel,QEvent::MouseButtonPress,{40,40});mouse(callback_cancel,QEvent::MouseMove,{80,40});
            mouse(callback_cancel,QEvent::MouseMove,{120,40});wait_events(260);
            if(callback_doc->can_undo()||callback_doc->data.active_plane()->raster->pixel(60,40).a)
                throw std::runtime_error("SPFL continues after callback cancellation");

            auto throwing_doc=spread_fixture();paintman::Canvas throwing(throwing_doc);configure_spread(throwing);
            throwing.pixels_changed=[&](QRect){
                throwing.pixels_changed={};throwing.cancel_gesture();throwing.tool="PNCL";throwing.options.color=red;
                mouse(throwing,QEvent::MouseButtonPress,{160,100});
                throw std::runtime_error("callback failed after starting a new gesture");
            };
            mouse(throwing,QEvent::MouseButtonPress,{40,40});mouse(throwing,QEvent::MouseMove,{80,40});
            mouse(throwing,QEvent::MouseButtonRelease,{160,100});
            if(!throwing_doc->can_undo()||throwing_doc->data.active_plane()->raster->pixel(160,100)!=red
                ||throwing_doc->data.active_plane()->raster->pixel(60,40).a)
                throw std::runtime_error("Old SPFL callback exception cancels a replacement gesture");

            auto spread_shared_doc=spread_fixture();paintman::Canvas first_view(spread_shared_doc),second_view(spread_shared_doc);
            configure_spread(first_view);second_view.resize(256,160);second_view.set_zoom(1);second_view.tool="PNCL";second_view.options.color=red;
            mouse(first_view,QEvent::MouseButtonPress,{40,40});mouse(first_view,QEvent::MouseMove,{80,40});
            mouse(second_view,QEvent::MouseButtonPress,{160,100});mouse(second_view,QEvent::MouseButtonRelease,{160,100});
            first_view.cancel_gesture();
            if(spread_shared_doc->state_generation()!=2||spread_shared_doc->data.active_plane()->raster->pixel(60,40)!=green)
                throw std::runtime_error("A second view overwrites or merges a live SPFL transaction");
            spread_shared_doc->undo();
            if(spread_shared_doc->data.active_plane()->raster->pixel(60,40)!=green||spread_shared_doc->data.active_plane()->raster->pixel(160,100).a)
                throw std::runtime_error("Second view undo baseline does not preserve prior SPFL commit");
            spread_shared_doc->undo();
            if(spread_shared_doc->data.active_plane()->raster->pixel(60,40).a)throw std::runtime_error("Cross-view SPFL baseline is stale");

            auto rebound_old=spread_fixture(),rebound_new=spread_fixture();
            paintman::Canvas rebound(rebound_old),remaining(rebound_old);configure_spread(rebound);
            remaining.resize(256,160);remaining.set_zoom(1);remaining.tool="PNCL";remaining.options.color=red;
            mouse(rebound,QEvent::MouseButtonPress,{40,40});mouse(rebound,QEvent::MouseMove,{80,40});
            mouse(rebound,QEvent::MouseButtonRelease,{80,40});rebound.document=rebound_new;
            mouse(remaining,QEvent::MouseButtonPress,{160,100});mouse(remaining,QEvent::MouseButtonRelease,{160,100});
            wait_events(260);rebound_old->undo();
            if(rebound_old->data.active_plane()->raster->pixel(60,40).a||rebound_old->can_undo()||rebound_new->can_undo())
                throw std::runtime_error("Rebound view hides its old pending owner from cross-view coordination");

            auto reentrant_old=spread_fixture(),reentrant_new=spread_fixture();
            spread_gap(*reentrant_new->data.active_plane()->raster,160,100);
            const auto reentrant_new_baseline=*reentrant_new->data.active_plane()->raster;
            paintman::Canvas reentrant(reentrant_old),contender(reentrant_old);configure_spread(reentrant);
            contender.resize(256,160);contender.set_zoom(1);contender.tool="PNCL";
            mouse(reentrant,QEvent::MouseButtonPress,{40,40});mouse(reentrant,QEvent::MouseMove,{80,40});
            mouse(reentrant,QEvent::MouseButtonRelease,{80,40});
            reentrant.pixels_changed=[&](QRect){
                reentrant.pixels_changed={};reentrant.document=reentrant_new;live_spread(reentrant);
                mouse(reentrant,QEvent::MouseButtonPress,{160,100});mouse(reentrant,QEvent::MouseMove,{200,100});
            };
            mouse(contender,QEvent::MouseButtonPress,{180,100});mouse(contender,QEvent::MouseButtonRelease,{180,100});
            if(!reentrant_new->data.active_plane()->raster->pixel(180,100).a||reentrant.document_handoff_ready()||reentrant_new->can_undo())
                throw std::runtime_error("Cross-view settlement cancels a callback-created gesture in another document");
            mouse(reentrant,QEvent::MouseButtonRelease,{200,100});reentrant.cancel_gesture();
            if(!reentrant_new->can_undo())throw std::runtime_error("Callback-created replacement-document gesture lost its baseline");
            reentrant_new->undo();
            if(!reentrant_new->data.active_plane()->raster->same_pixels(reentrant_new_baseline))
                throw std::runtime_error("Callback-created replacement-document gesture cannot restore its original baseline");

            auto cancel_reentrant_doc=spread_fixture();
            spread_gap(*cancel_reentrant_doc->data.active_plane()->raster,160,100);
            const auto cancel_reentrant_baseline=*cancel_reentrant_doc->data.active_plane()->raster;
            paintman::Canvas cancel_owner(cancel_reentrant_doc);live_spread(cancel_owner);
            mouse(cancel_owner,QEvent::MouseButtonPress,{40,40});mouse(cancel_owner,QEvent::MouseMove,{80,40});
            cancel_owner.pixels_changed=[&](QRect){
                cancel_owner.pixels_changed={};mouse(cancel_owner,QEvent::MouseButtonPress,{160,100});
                mouse(cancel_owner,QEvent::MouseMove,{200,100});
            };
            // Menu settlement rolls back held SPFL; cross-view settlement above
            // deliberately flushes SPFL instead, so it is a different boundary.
            if(cancel_owner.settle_for_edit()||cancel_owner.document_handoff_ready()
                ||cancel_reentrant_doc->can_undo()||cancel_reentrant_doc->data.active_plane()->raster->pixel(60,40).a
                ||!cancel_reentrant_doc->data.active_plane()->raster->pixel(180,100).a)
                throw std::runtime_error("Rollback settlement destroys a callback-created replacement gesture");
            mouse(cancel_owner,QEvent::MouseButtonRelease,{200,100});cancel_owner.cancel_gesture();
            if(!cancel_reentrant_doc->can_undo())throw std::runtime_error("Replacement Spread gesture lost its history boundary");
            cancel_reentrant_doc->undo();
            if(cancel_reentrant_doc->can_undo()||!cancel_reentrant_doc->data.active_plane()->raster->same_pixels(cancel_reentrant_baseline))
                throw std::runtime_error("Rollback callback does not preserve one complete replacement-gesture baseline");

            auto switched_doc=spread_fixture();
            switched_doc->data.layers[0].planes.push_back(switched_doc->data.layers[0].planes[0]);
            paintman::Canvas switched(switched_doc);configure_spread(switched);
            mouse(switched,QEvent::MouseButtonPress,{40,40});mouse(switched,QEvent::MouseMove,{80,40});
            switched_doc->data.layers[0].current_plane=1;wait_events(260);
            if(!switched_doc->can_undo()||switched_doc->data.layers[0].current_plane!=1
                ||switched_doc->data.layers[0].planes[0].raster->pixel(60,40)!=green)
                throw std::runtime_error("Plane selection change loses a pending SPFL transaction");
            switched_doc->undo();
            if(switched_doc->data.layers[0].current_plane!=1||switched_doc->data.layers[0].planes[0].raster->pixel(60,40).a)
                throw std::runtime_error("Old target SPFL cannot undo after plane selection changes");
            switched_doc->redo();
            if(switched_doc->data.layers[0].current_plane!=1||switched_doc->data.layers[0].planes[0].raster->pixel(60,40)!=green)
                throw std::runtime_error("Old target SPFL redo resets the newer plane selection");

            auto invalid_delay_doc=spread_fixture();paintman::Canvas invalid_delay(invalid_delay_doc);configure_spread(invalid_delay);
            bool delay_rejected=false;invalid_delay.error=[&](QString){delay_rejected=true;};
            invalid_delay.fill_settings.undo_time_seconds=std::numeric_limits<double>::quiet_NaN();
            mouse(invalid_delay,QEvent::MouseButtonPress,{40,40});mouse(invalid_delay,QEvent::MouseMove,{80,40});
            if(!delay_rejected||invalid_delay_doc->can_undo()||invalid_delay_doc->data.active_plane()->raster->pixel(60,40).a)
                throw std::runtime_error("Unsafe UndoTime reaches a live SPFL mutation");

            for(bool delete_on_commit:{false,true}){
                auto dying_doc=spread_fixture();auto* dying=new paintman::Canvas(dying_doc);configure_spread(*dying);
                QPointer<paintman::Canvas> guarded_dying(dying);
                dying->pixels_changed=[&,dying_doc,delete_on_commit](QRect){
                    if(!delete_on_commit||dying_doc->can_undo())delete guarded_dying.data();
                };
                mouse(*dying,QEvent::MouseButtonPress,{40,40});mouse(*dying,QEvent::MouseMove,{80,40});
                wait_events(260);
                if(guarded_dying)throw std::runtime_error("SPFL notification destruction fixture did not execute");
            }

        }

        int relayed_damage=0;cancel_check.pixels_changed=[&](QRect){++relayed_damage;};
        cancel_doc->data.active_plane()->raster->set_pixel(10,10,retas::Pixel::rgba8(90,100,110));
        cancel_check.refresh_damage(QRect(10,10,1,1));
        if(cancel_check.view_cache().pixel(10,10)!=qRgb(0,0,0)||relayed_damage)
            throw std::runtime_error("Sibling damage refresh is stale or recursively republishes damage");

        auto overlay_data=retas::make_document(256,160);
        overlay_data.active_plane()->raster->set_pixel(22,32,retas::Pixel::rgba8(20,40,200));
        auto overlay_doc=std::make_shared<retas::Document>(std::move(overlay_data));
        paintman::Canvas overlay(overlay_doc);overlay.resize(256,160);overlay.set_zoom(1);
        auto reference=std::make_shared<retas::Raster>(4,4,32,144);
        retas::fill_rectangle(*reference,{0,0,4,4},retas::Pixel::rgba8(255,0,0));
        QTransform reference_to_document;reference_to_document.translate(20,30);
        auto reference_mode=paintman::LightTableDisplayMode::Color;
        overlay.light_table_render_items=[&]{
            paintman::LightTableRenderItem item;item.id=7;item.raster=reference;
            item.reference_to_document=reference_to_document;item.opacity=0.5;item.effective_opacity_percent=50;item.display_mode=reference_mode;
            return std::vector<paintman::LightTableRenderItem>{std::move(item)};
        };
        const auto overlay_generation=overlay_doc->state_generation();
        const auto true_pixels=overlay.display_cache().copy();
        QImage rendered(overlay.size(),QImage::Format_ARGB32);rendered.fill(Qt::transparent);overlay.render(&rendered);
        const auto translucent_reference=rendered.pixelColor(21,31);
        if(std::abs(translucent_reference.red()-255)>1||std::abs(translucent_reference.green()-127)>1
            ||std::abs(translucent_reference.blue()-127)>1||rendered.pixel(22,32)!=qRgb(20,40,200))
            throw std::runtime_error("Light Table transform/opacity/order does not render below document pixels");
        if(overlay.display_cache()!=true_pixels||overlay_doc->modified()||overlay_doc->can_undo()
            ||overlay_doc->state_generation()!=overlay_generation)
            throw std::runtime_error("Light Table rendering changes document pixels, cache, dirty state, or history");
        auto processed_reference=std::make_shared<retas::Raster>(4,4,32,144);
        retas::fill_rectangle(*processed_reference,{0,0,4,4},retas::Pixel::rgba8(0,0,255));
        reference=processed_reference;reference_mode=paintman::LightTableDisplayMode::Monotone;
        rendered.fill(Qt::transparent);overlay.render(&rendered);
        const auto processed_pixel=rendered.pixelColor(21,31);
        if(std::abs(processed_pixel.red()-192)>1||std::abs(processed_pixel.green()-192)>1
            ||processed_pixel.blue()!=255)
            throw std::runtime_error("Canvas does not retain mapped reference colors and the native non-SeeThrough squared weight");
        overlay.light_table_render_items={};rendered.fill(Qt::transparent);overlay.render(&rendered);
        if(rendered.pixel(21,31)!=qRgb(255,255,255)||qAlpha(overlay.display_cache().pixel(21,31)))
            throw std::runtime_error("Light Table source is baked into the normal display/export cache");

        QTemporaryDir files;
        if(!files.isValid())throw std::runtime_error("Cannot create a temporary save directory");
        auto cel=paintman::native_path(files.filePath(QString::fromUtf8("笔压画稿.cel")));
        small->save(cel);
        auto reopened=retas::decode_cel(retas::read_file(cel));
        if(!reopened.active_plane()->raster->same_pixels(*small->data.active_plane()->raster))
            throw std::runtime_error("Edited CEL pixels changed after saving to a Chinese path");
        const auto exported=paintman::display_image(small->data.composite());
        for(const auto& extension:{"png","tiff"}){
            auto filename=files.filePath(QString::fromUtf8("笔压导出.")+extension);
            if(!exported.save(filename))throw std::runtime_error(std::string("Missing export codec: ")+extension);
            QImage imported(filename);
            if(imported.size()!=exported.size())throw std::runtime_error("Exported image cannot be reopened");
            for(int y=0;y<exported.height();++y)for(int x=0;x<exported.width();++x){
                auto actual=imported.pixel(x,y),expected=exported.pixel(x,y);
                if(qAlpha(actual)!=qAlpha(expected)||(qAlpha(expected)&&actual!=expected))
                    throw std::runtime_error("Visible export pixels changed after reopening");
            }
        }
        for(const auto& extension:{"png","tif","tga","sgi","pic","bmp","dib","jpg"}){
            const auto path=files.filePath(QString::fromUtf8("通用图像导出.")+extension);
            paintman::ImageExportOptions options;options.tga.depth=32;options.bmp_force24=false;
            auto source=retas::Raster(4,2,32,300);source.set_pixel(1,1,retas::Pixel::rgba8(200,50,30,127));source.set_pixel(2,0,retas::Pixel::rgba8(71,89,93,0));
            paintman::write_image_file(path,source,options);const auto loaded=paintman::read_image_file(path);
            if(std::string_view(extension)=="png"&&std::abs(loaded.resolution-300)>0.03)throw std::runtime_error("PNG physical resolution did not survive export/import");
            if(loaded.width!=4||loaded.height!=2)throw std::runtime_error("Common image dimensions changed");
            if(std::string_view(extension)=="png"||std::string_view(extension)=="tif"||std::string_view(extension)=="tga"||std::string_view(extension)=="sgi"||std::string_view(extension)=="pic"||std::string_view(extension)=="bmp"||std::string_view(extension)=="dib")
                if(loaded.pixel(1,1)!=source.pixel(1,1)||loaded.pixel(2,0)!=source.pixel(2,0))throw std::runtime_error(std::string("Lossless image RGBA changed: ")+extension);
        }
        QImage wide(1,1,QImage::Format_RGBA64);reinterpret_cast<QRgba64*>(wide.scanLine(0))[0]=QRgba64::fromRgba64(0x12ff,0x5601,0x9aff,0xdef0);
        const auto wide_path=files.filePath("16位.png");if(!wide.save(wide_path))throw std::runtime_error("16-bit PNG fixture could not be written");
        if(paintman::read_image_file(wide_path).pixel(0,0)!=retas::Pixel::rgba8(0x12,0x56,0x9a,0xde))throw std::runtime_error("PNG strip-16 must use high bytes");
        retas::Raster wide_source(1,1,64);wide_source.set_pixel(0,0,{0x0100,0x12ff,0x9aff,0xffff});
        const auto wide_export=files.filePath("高字节导出.png");paintman::write_image_file(wide_export,wide_source);
        if(paintman::read_image_file(wide_export).pixel(0,0)!=retas::Pixel::rgba8(0x0100/257,0x12ff/257,0x9aff/257,255))throw std::runtime_error("PNG default source64 export uses native division by257");
        if(paintman::image_export_path("画稿","Targa (*.tga)")!="画稿.tga")throw std::runtime_error("Export filter must supply missing extension");
        std::cout<<"PASS canvas input contracts\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}
}
