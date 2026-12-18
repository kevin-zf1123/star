#include "canvas.hpp"
#include "retas/guide_tool.hpp"
#include "retas/numeric.hpp"
#include <QPointer>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <type_traits>

namespace paintman {
retas::ViewPoint Canvas::GuideEditSession::map(retas::ViewPoint raw) const {
    if(mapper)return mapper->guide_point(raw,{drawable.x(),drawable.y()});
    const auto point=inverse.map(QPointF(raw.x,raw.y));
    const auto x=retas::legacy_rt_double_to_int(point.x()),y=retas::legacy_rt_double_to_int(point.y());
    if(!x||!y)throw std::invalid_argument("参考线的视图映射超出支持范围。");
    return {*x,*y};
}
bool Canvas::guide_edit_owned() const noexcept {
    if(!guide_edit_session_)return false;
    const auto& s=*guide_edit_session_;const auto& guide=s.owner->guide;
    if(s.owner->guide_generation()!=s.guide_generation||guide.records.size()!=s.count)return false;
    const auto& record=guide.records[s.index];
    return record.position==s.expected.position&&record.orientation==s.expected.orientation;
}
bool Canvas::guide_edit_target_matches() const {
    if(!guide_edit_session_||tool!="SLOB"||document!=guide_edit_session_->owner||!document->guide.enabled
        ||document->state_generation()!=guide_edit_session_->generation||!guide_edit_owned()
        ||drawable_rect()!=guide_edit_session_->drawable||document_to_viewport()!=guide_edit_session_->transform)return false;
    const auto& s=*guide_edit_session_;
    // Mode-0 capture includes other already-marked records. A stale snapshot
    // must not later undo a newer edit to one of those additional slots.
    for(const auto& snapshot:s.pending)
        if(document->guide.records[snapshot.index]!=(snapshot.index==s.index?s.expected:snapshot.record))return false;
    return true;
}
bool Canvas::rollback_guide_edit() noexcept {
    if(!guide_edit_owned())return false;
    const auto& s=*guide_edit_session_;auto& record=s.owner->guide.records[s.index];
    record.position=s.original.position;
    if(record.marker==s.expected.marker)record.marker=s.original.marker;
    return true;
}
void Canvas::notify_guide_edit(bool context){
    if(!guide_edit_session_)return;
    const QPointer<Canvas> alive(this);const auto serial=fill_session_serial_;const auto owner=guide_edit_session_->owner;
    const auto notify=pixels_changed;const auto changed_callback=changed;
    redraw_guide_views(owner);
    if(notify)try{notify({});}catch(...){if(alive&&serial==fill_session_serial_&&guide_edit_session_)throw;}
    if(!alive||serial!=fill_session_serial_||!guide_edit_session_)return;
    if(!guide_edit_target_matches()){cancel_gesture();return;}
    if(context&&changed_callback)try{changed_callback();}catch(...){if(alive&&serial==fill_session_serial_&&guide_edit_session_)throw;}
    if(alive&&serial==fill_session_serial_&&guide_edit_session_&&!guide_edit_target_matches())cancel_gesture();
}
bool Canvas::begin_guide_edit(QPointF point){
    if(!document||tool!="SLOB"||!document_handoff_ready()||!document->guide.enabled)return false;
    const auto raw=retas::truncate_view_point(point.x(),point.y());
    if(!drawable_rect().contains(QPoint(raw.x,raw.y)))return false;
    if(!settle_other_views()||tool!="SLOB"||!document->guide.enabled)return false;
    GuideEditSession session;session.owner=document;session.generation=document->state_generation();
    session.guide_generation=document->guide_generation();session.drawable=drawable_rect();session.transform=document_to_viewport();
    bool invertible=false;session.inverse=session.transform.inverted(&invertible);
    if(!invertible)throw std::invalid_argument("参考线的视图无效。");
    if(auto native=native_viewport_projection())session.mapper=native->layer_move_mapper();
    session.press=raw;
    auto probe=session.map(session.press);
    if(session.mapper){
        // Hit-test uses sub_454C30's integer mapping; movement separately
        // uses sub_45A070's continuous mapping with final legacy rounding.
        probe=session.mapper->map({
            std::bit_cast<std::int32_t>(std::uint32_t(session.press.x)-std::uint32_t(session.drawable.x())),
            std::bit_cast<std::int32_t>(std::uint32_t(session.press.y)-std::uint32_t(session.drawable.y()))});
    }
    const auto hit=retas::hit_guide(document->guide,probe,document->data.base.dpi,zoom_);
    if(!hit)return false;
    session.index=*hit;session.count=document->guide.records.size();
    session.original=document->guide.records[*hit];session.expected=session.original;session.expected.marker=1;
    // Allocate the native marker-bearing capture before publishing marker 1.
    for(std::size_t index=0;index<session.count;++index){
        const auto& record=index==*hit?session.expected:document->guide.records[index];
        if(record.marker)session.pending.push_back({index,record});
    }
    document->guide.records[*hit].marker=1;guide_edit_session_=std::move(session);
    drawing_=true;gesture_damage_={};++fill_session_serial_;
    const QPointer<Canvas> alive(this);const auto serial=fill_session_serial_;grabMouse();
    if(!alive||serial!=fill_session_serial_||!guide_edit_session_)return false;
    if(!guide_edit_target_matches()){cancel_gesture();return false;}
    notify_guide_edit(true);
    return alive&&serial==fill_session_serial_&&guide_edit_session_.has_value();
}
void Canvas::move_guide_edit(QPointF point){
    if(!guide_edit_target_matches())throw std::runtime_error("参考线的目标或视图已改变，手势已取消。");
    auto& s=*guide_edit_session_;const auto raw=retas::truncate_view_point(point.x(),point.y());
    // Native +90/+94 never advance past the press: returning exactly to the
    // press skips this update and leaves the previously accepted Length.
    if(raw==s.press)return;
    const auto mapped=s.map(raw);const auto dpi=document->data.base.dpi;
    if(!std::isfinite(dpi)||dpi<=0)throw std::invalid_argument("参考线分辨率无效。");
    s.expected.position={double(s.expected.orientation?mapped.x:mapped.y),0,dpi};
    document->guide.records[s.index].position=s.expected.position;s.moved=true;
    notify_guide_edit(false);
}
void Canvas::finish_guide_edit(QPointF point){
    if(!guide_edit_target_matches())throw std::runtime_error("参考线的目标或视图已改变，手势已取消。");
    auto& s=*guide_edit_session_;const auto owner=s.owner;const auto area=s.drawable;
    const auto outcome=retas::guide_edit_release(retas::truncate_view_point(point.x(),point.y()),
        {area.x(),area.y(),area.width(),area.height()},s.expected.orientation,s.moved);
    s.expected.marker=0;owner->guide.records[s.index].marker=0;
    if(outcome==retas::GuideRelease::Modified)owner->commit_guide_edit(s.pending,retas::GuideEditMode::Modified,"参考线移动");
    else if(outcome==retas::GuideRelease::Removed){
        owner->commit_guide_edit(s.pending,retas::GuideEditMode::Removed,"删除参考线");
        static_assert(std::is_nothrow_move_assignable_v<retas::GuideRecord>);
        owner->guide.records.erase(owner->guide.records.begin()+s.index);
    }
    // KeepWithoutHistory intentionally keeps the live Length and drops the
    // staged item. No ordinary dirty/history change accompanies that branch.
    guide_edit_session_.reset();drawing_=false;gesture_damage_={};
    const QPointer<Canvas> alive(this);const auto serial=fill_session_serial_;
    const auto notify=pixels_changed;const auto changed_callback=changed;const auto report=error;
    if(QWidget::mouseGrabber()==this)releaseMouse();redraw_guide_views(owner);
    if(!alive||serial!=fill_session_serial_)return;
    const auto failed=[&](const std::exception& e){if(alive&&report)try{report(QString::fromUtf8(e.what()));}catch(...){};};
    if(notify)try{notify({});}catch(const std::exception& e){failed(e);}catch(...){}
    if(alive&&serial==fill_session_serial_&&changed_callback)try{changed_callback();}catch(const std::exception& e){failed(e);}catch(...){}
}
}
