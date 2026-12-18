#include "canvas.hpp"
#include "retas/numeric.hpp"
#include <QPointer>
#include <cmath>
#include <stdexcept>

namespace paintman {
retas::ViewPoint Canvas::GuideCreateSession::map(retas::ViewPoint raw) const {
    if(mapper)return mapper->guide_point(raw,{drawable.x(),drawable.y()});
    // Continuous/fractional Canvas projections are an existing view extension.
    // Guide keeps fractions until the final native legacy rounding operation.
    const auto point=inverse.map(QPointF(raw.x,raw.y));
    const auto x=retas::legacy_rt_double_to_int(point.x()),y=retas::legacy_rt_double_to_int(point.y());
    if(!x||!y)throw std::invalid_argument("参考线的视图映射超出支持范围。");
    return {*x,*y};
}
bool Canvas::guide_create_owned() const noexcept {
    if(!guide_create_session_)return false;
    const auto& session=*guide_create_session_;const auto& guide=session.owner->guide;
    return session.owner->guide_generation()==session.guide_generation
        &&guide.records.size()==session.original_count+std::size_t(session.appended)
        &&(!session.appended||guide.records.back()==session.expected);
}
bool Canvas::guide_create_target_matches() const {
    return guide_create_session_&&document==guide_create_session_->owner&&measure_visible_
        &&document->state_generation()==guide_create_session_->generation
        &&drawable_rect()==guide_create_session_->drawable&&document_to_viewport()==guide_create_session_->transform
        &&guide_create_owned();
}
bool Canvas::rollback_guide_create() noexcept {
    if(!guide_create_session_||!guide_create_session_->appended||!guide_create_owned())return false;
    guide_create_session_->owner->guide.records.pop_back();return true;
}
bool Canvas::begin_guide_create(QPointF point){
    if(!document||!measure_visible_||!document_handoff_ready())return false;
    const auto raw=retas::truncate_view_point(point.x(),point.y());const auto area=drawable_rect();
    if(area.contains(QPoint(raw.x,raw.y)))return false;
    if(!settle_other_views()||!measure_visible_||area!=drawable_rect())return false;
    GuideCreateSession session;session.owner=document;session.generation=document->state_generation();
    session.guide_generation=document->guide_generation();session.original_count=document->guide.records.size();
    session.drawable=area;session.transform=document_to_viewport();bool invertible=false;
    session.inverse=session.transform.inverted(&invertible);
    if(!invertible)throw std::invalid_argument("参考线的视图无效。");
    if(auto native=native_viewport_projection())session.mapper=native->layer_move_mapper();
    // sub_468730 arms before classifying. The left band selects X; the top
    // band, corner, and other unconsumed points outside the drawable default Y.
    if(raw.x>=area.x()-22&&raw.x<area.x()&&raw.y>=area.y()&&raw.y<area.y()+area.height())session.orientation=1;
    (void)session.map(raw); // Reject invalid coordinates before capture/state publication.
    guide_create_session_=std::move(session);drawing_=true;gesture_damage_={};++fill_session_serial_;
    const QPointer<Canvas> alive(this);const auto serial=fill_session_serial_;grabMouse();
    if(!alive||serial!=fill_session_serial_||!guide_create_session_)return false;
    if(!guide_create_target_matches()){cancel_gesture();return false;}
    return true;
}
void Canvas::move_guide_create(QPointF point){
    if(!guide_create_target_matches())throw std::runtime_error("参考线的目标或视图已改变，手势已取消。");
    auto& session=*guide_create_session_;const auto mapped=session.map(retas::truncate_view_point(point.x(),point.y()));
    const auto dpi=document->data.base.dpi;
    if(!std::isfinite(dpi)||dpi<=0)throw std::invalid_argument("参考线的分辨率无效。");
    const retas::Length position{double(session.orientation?mapped.x:mapped.y),0,dpi};
    const bool first=!session.appended;
    if(first){
        const retas::GuideRecord record{position,session.orientation,0};
        session.owner->guide.records.push_back(record);session.expected=record;session.appended=true;
    }else{
        session.owner->guide.records.back().position=position;session.expected.position=position;
    }
    const auto owner=session.owner;const auto serial=fill_session_serial_;const QPointer<Canvas> alive(this);
    // Original only invokes reveal when the per-view flag is false. A true
    // flag paired with a false shared gate deliberately remains hidden.
    if(first&&!guide_visible)set_guide_visible(true);
    redraw_guide_views(owner);
    if(!alive||serial!=fill_session_serial_||!guide_create_session_)return;
    const auto notify=pixels_changed;const auto notify_changed=changed;
    if(notify)try{notify({});}catch(...){if(alive&&serial==fill_session_serial_&&guide_create_session_)throw;}
    // HAND/ZOOM/SPUI do not increment the drawing serial. If a callback
    // settled this Guide and began one of them, its new session owns the view.
    if(!alive||serial!=fill_session_serial_||!guide_create_session_)return;
    if(!guide_create_target_matches()){cancel_gesture();return;}
    if(alive&&serial==fill_session_serial_&&first&&notify_changed)
        try{notify_changed();}catch(...){if(alive&&serial==fill_session_serial_&&guide_create_session_)throw;}
    if(alive&&serial==fill_session_serial_&&guide_create_session_&&!guide_create_target_matches())cancel_gesture();
}
void Canvas::finish_guide_create(QPointF point){
    if(!guide_create_target_matches())throw std::runtime_error("参考线的目标或视图已改变，手势已取消。");
    const auto& session=*guide_create_session_;const auto raw=retas::truncate_view_point(point.x(),point.y());
    const auto area=session.drawable;const auto owner=session.owner;
    const bool inside=session.orientation==1?(raw.x>area.x()&&raw.x<area.x()+area.width())
        :(raw.y>area.y()&&raw.y<area.y()+area.height());
    const bool created=session.appended&&inside;
    if(created)owner->commit_guide_created(session.original_count,"创建参考线");
    else rollback_guide_create();
    guide_create_session_.reset();drawing_=false;gesture_damage_={};
    const QPointer<Canvas> alive(this);const auto serial=fill_session_serial_;
    const auto notify=pixels_changed;const auto notify_changed=changed;const auto report=error;
    if(QWidget::mouseGrabber()==this)releaseMouse();
    redraw_guide_views(owner);
    if(!alive||serial!=fill_session_serial_)return;
    // Publication has completed; notification failure must not roll it back.
    const auto failed=[&](const std::exception& e){if(alive&&report)try{report(QString::fromUtf8(e.what()));}catch(...){};};
    if(notify)try{notify({});}catch(const std::exception& e){failed(e);}catch(...){}
    if(alive&&serial==fill_session_serial_&&notify_changed)try{notify_changed();}catch(const std::exception& e){failed(e);}catch(...){}
}
}
