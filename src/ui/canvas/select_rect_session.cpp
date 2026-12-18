#include "canvas.hpp"
#include <QPainter>
#include <QPointer>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace paintman {
namespace {
int integer(double n){if(!std::isfinite(n)||n<std::numeric_limits<int>::min()||n>std::numeric_limits<int>::max())throw std::invalid_argument("选择坐标超出支持范围。");return int(n);}
float angle(QPointF delta){return float(std::atan2(delta.y(),delta.x())/double(0.017453292f));}
float difference(float a,float b){float d=a-b;while(d>180)d-=360;while(d< -180)d+=360;return d;}
}
void Canvas::set_selection_view_orientation(int degrees,bool mx,bool my){
    degrees%=360;
    if(selection_view_degrees_==degrees&&selection_view_mirror_x_==mx&&selection_view_mirror_y_==my)return;
    auto native=clamped_native_viewport_projection();const auto owner=document;const auto old_zoom=zoom_;const auto old_pan=pan_;const auto old_size=size();const auto old_orientation=selection_view_orientation();const auto generation=owner->state_generation();
    const QPointer<Canvas> alive(this);cancel_gesture();if(!alive||document!=owner||owner->state_generation()!=generation||zoom_!=old_zoom||pan_!=old_pan||size()!=old_size||selection_view_orientation()!=old_orientation||!document_handoff_ready())return;
    selection_view_degrees_=degrees;selection_view_mirror_x_=mx;selection_view_mirror_y_=my;
    if(native){native->set_orientation(native_view_orientation());const auto area=drawable_rect();pan_=QPointF(native->origin().x+area.x(),native->origin().y+area.y())-viewport_origin(zoom_);}
    update();
}
bool Canvas::rect_target_matches() const {
    if(!rect_session_||!document||tool!="SLRC")return false;const auto& s=*rect_session_;
    return document==s.owner&&document->state_generation()==s.generation&&document->region_selection_generation()==s.selection_generation
        &&document->region_selection==s.selection&&document_to_viewport()==s.viewport&&size()==s.viewport_size;
}
void Canvas::begin_rect(QPointF raw,Qt::KeyboardModifiers modifiers){
    if(!document||tool!="SLRC")return;
    if(rect_session_){if(!rect_target_matches())throw std::runtime_error("选区或视图已改变。");if(rect_session_->rotating){move_rect(raw,modifiers);commit_rect();}return;}
    const QPointer<Canvas> alive(this);if(!settle_other_views()||!alive||!document||tool!="SLRC"||drawing_)return;begin_lasso(raw,modifiers,false,true);
    if(!alive||lasso_session_||drawing_||!document||tool!="SLRC")return;
    const auto settings=select_rect_settings;
    if(settings.create_type<0||settings.create_type>3||settings.validation_mode<0||settings.validation_mode>3||settings.shape_type<0||settings.shape_type>1)
        throw std::invalid_argument("矩形选择参数无效。");
    if(!std::isfinite(settings.rate_width)||!std::isfinite(settings.rate_height)||settings.rate_width<=0||settings.rate_height<=0)
        throw std::invalid_argument("矩形选择比例无效。");
    RectSession s;s.owner=document;s.generation=document->state_generation();s.selection_generation=document->region_selection_generation();s.selection=document->region_selection;
    s.settings=settings;s.viewport=document_to_viewport();s.viewport_size=size();int mode=settings.create_type;
    if(s.selection.active()){if(modifiers&Qt::ShiftModifier)mode=modifiers&Qt::AltModifier?3:1;else if(modifiers&Qt::AltModifier)mode=2;}
    s.combine=static_cast<retas::SelectionCombine>(mode);s.shift_latched=s.selection.active()&&(modifiers&Qt::ShiftModifier);s.anchor=begin_snap(raw);s.tip=s.anchor;
    integer(s.anchor.x());integer(s.anchor.y());rect_session_=std::move(s);drawing_=true;++fill_session_serial_;update();
}
void Canvas::move_rect(QPointF raw,Qt::KeyboardModifiers modifiers){
    if(!rect_target_matches())throw std::runtime_error("选择期间画稿、选区或视图已改变。");auto& s=*rect_session_;
    auto point=document_point(raw);integer(point.x());integer(point.y());
    if(s.rotating){
        const float current=angle(point-s.center),delta=difference(current,s.base_angle);
        if(s.latched&&std::abs(delta)>5)s.latched=false;
        if(!s.latched)s.angle=(s.settings.angle_lock||(modifiers&Qt::ShiftModifier))?float(std::floor((delta+22.5f)/45.0f)*45.0f):delta;
    }else{
        if(s.settings.hv_rate_lock||(!s.shift_latched&&(modifiers&Qt::ShiftModifier))){
            const auto fixed=retas::selection_ratio_point({s.anchor.x(),s.anchor.y()},{point.x(),point.y()},s.settings.rate_height/s.settings.rate_width);point={fixed.x,fixed.y};
        }else if(gesture_snap_.configured)if(const auto hit=snap_client_point(raw))point=*hit;
        s.tip=point;s.center=s.settings.start_center?s.anchor:(s.anchor+point)/2.0;
        const auto delta=point-s.anchor;const auto factor=s.settings.start_center?1.0:0.5;s.radii={std::abs(delta.x())*factor,std::abs(delta.y())*factor};
    }
    update();
}
void Canvas::finish_rect(QPointF raw,Qt::KeyboardModifiers modifiers){
    if(!rect_session_||rect_session_->rotating)return;move_rect(raw,modifiers);
    const auto delta=rect_session_->tip-rect_session_->anchor;const auto dx=std::abs(std::int64_t(integer(delta.x()))),dy=std::abs(std::int64_t(integer(delta.y())));
    if(dx<1||dy<1||(dx<3&&dy<3)){cancel_gesture();return;}
    if(rect_session_->settings.use_rotate){auto& s=*rect_session_;s.rotating=true;s.latched=true;s.base_angle=angle(s.tip-s.center);s.angle=0;update();return;}
    commit_rect();
}
void Canvas::commit_rect(){
    if(!rect_target_matches())throw std::runtime_error("提交选区期间画稿或选区已改变。");
    const auto s=*rect_session_;const auto owner=s.owner;const bool materializing=owner->has_floating_selection();
    owner->edit_region_selection("矩形／椭圆选择",[&](const retas::DocumentData& data,const retas::RegionSelection& previous){
        if(!rect_target_matches())throw std::runtime_error("准备选区期间画稿已改变。");
        if(!s.settings.shape_type&&s.combine==retas::SelectionCombine::Replace&&!s.settings.validation_mode&&s.angle==0){
            const int x=integer(s.center.x()-s.radii.x()),y=integer(s.center.y()-s.radii.y());
            const int w=integer(2*s.radii.x()),h=integer(2*s.radii.y());const auto width=data.base.width(),height=data.base.height();
            const auto left=std::clamp<std::int64_t>(x,0,width),top=std::clamp<std::int64_t>(y,0,height);
            const auto right=std::clamp<std::int64_t>(std::int64_t(x)+w,left,width),bottom=std::clamp<std::int64_t>(std::int64_t(y)+h,top,height);
            if(right<=left||bottom<=top)return previous;
            return retas::rectangle_selection({integer(double(left)-previous.origin[0]),integer(double(top)-previous.origin[1]),int(right-left),int(bottom-top)},
                previous.origin,retas::selection_carrier_size(previous,width,height));
        }
        const auto result=retas::selection_shape_mask(s.settings,{s.center.x(),s.center.y()},{s.radii.x(),s.radii.y()},(s.angle<0?s.angle+360.0f:s.angle),previous,data.base.width(),data.base.height(),data.base.dpi);
        retas::SelectionMaskValidator validator;if(s.settings.validation_mode)validator=[&](retas::Rect& bounds,retas::BinaryMask& mask){return retas::validate_selection_mask(data,previous,s.settings.validation_mode,bounds,mask);};
        return retas::combine_selection_mask(previous,s.combine,data.base.width(),data.base.height(),result.bounds,*result.mask,validator);
    });
    const QPointer<Canvas> alive(this);const auto notify=changed;const auto report=error;
    rect_session_.reset();drawing_=false;gesture_snap_={};const auto serial=++fill_session_serial_;
    Canvas::redraw_selection_views(owner);
    if(materializing){try{Canvas::refresh_content_views(owner);}catch(const std::exception& e){if(alive&&report)try{report(QString::fromUtf8(e.what()));}catch(...){}}catch(...){}return;}
    if(alive&&document==owner&&fill_session_serial_==serial&&document_handoff_ready()&&notify)try{notify();}catch(const std::exception& e){if(alive&&report)try{report(QString::fromUtf8(e.what()));}catch(...){}}catch(...){}
}
void Canvas::paint_rect_preview(QPainter& p){
    if(!rect_session_)return;const auto& s=*rect_session_;
    p.save();p.translate(s.center);p.rotate(s.angle);QPen pen(Qt::black,1,Qt::DashLine);pen.setCosmetic(true);p.setPen(pen);p.setBrush(Qt::NoBrush);
    const QRectF bounds(-s.radii.x(),-s.radii.y(),2*s.radii.x(),2*s.radii.y());if(s.settings.shape_type)p.drawEllipse(bounds);else p.drawRect(bounds);p.restore();
}
}
