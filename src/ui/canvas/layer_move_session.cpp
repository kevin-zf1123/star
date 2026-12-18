#include "canvas.hpp"
#include "retas/numeric.hpp"
#include "../../document/vector_document_geometry.hpp"
#include <QKeyEvent>
#include <QPointer>
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace paintman {
namespace {
int integer(std::int64_t value){
    if(value<std::numeric_limits<int>::min()||value>std::numeric_limits<int>::max())throw std::invalid_argument("图层移动增量超出支持范围。");
    return static_cast<int>(value);
}
bool finite(const QTransform& t){
    return std::isfinite(t.m11())&&std::isfinite(t.m12())&&std::isfinite(t.m13())
        &&std::isfinite(t.m21())&&std::isfinite(t.m22())&&std::isfinite(t.m23())
        &&std::isfinite(t.m31())&&std::isfinite(t.m32())&&std::isfinite(t.m33());
}
QRect bounds(const retas::DocumentData& data,const std::vector<std::size_t>& selected){
    QRect result;const auto width=data.base.width(),height=data.base.height();
    for(const auto index:selected){
        const auto& layer=data.layers.at(index);if(!retas::layer_move_eligible(layer))continue;
        const auto& c=layer.common;
        const auto left=std::max<std::int64_t>(0,c.x),top=std::max<std::int64_t>(0,c.y);
        const auto right=std::min<std::int64_t>(width,std::int64_t(c.x)+c.width);
        const auto bottom=std::min<std::int64_t>(height,std::int64_t(c.y)+c.height);
        if(left<right&&top<bottom)result=result.united(QRect(int(left),int(top),int(right-left),int(bottom-top)));
    }
    return result;
}
}
retas::ViewPoint Canvas::LayerMoveSession::map(retas::ViewPoint point) const {
    if(native_viewport)return native_viewport->layer_move_point({
        std::bit_cast<std::int32_t>(std::uint32_t(point.x)-std::uint32_t(drawable_origin.x())),
        std::bit_cast<std::int32_t>(std::uint32_t(point.y)-std::uint32_t(drawable_origin.y()))});
    // User extension: preserve the existing continuous Canvas projection,
    // including anchored Zoom and fractional reference-panel synchronization.
    const auto mapped=inverse.map(QPointF(point.x,point.y));
    const auto x=retas::legacy_rt_double_to_int(mapped.x()),y=retas::legacy_rt_double_to_int(mapped.y());
    if(!x||!y)throw std::invalid_argument("图层移动的视图映射超出支持范围。");
    return {*x,*y};
}
void Canvas::set_layer_move_settings(retas::LayerMoveSettings settings){
    if(layer_move_settings==settings)return;
    // Publish before cancellation callbacks. A callback may select a newer
    // mode or begin a new gesture; neither should be overwritten on return.
    layer_move_settings=settings;
    if(layer_move_session_)cancel_gesture();
}
bool Canvas::settle_layer_move_view_change(){
    if(!text_session_&&!light_move_session_&&!layer_move_session_&&!guide_create_session_&&!guide_edit_session_)return true;
    const QPointer<Canvas> alive(this);const auto owner=document;const auto generation=owner->state_generation();
    const auto transform=document_to_viewport();const auto viewport_size=size();cancel_gesture();
    return alive&&document==owner&&owner->state_generation()==generation&&document_handoff_ready()
        &&transform==document_to_viewport()&&viewport_size==size();
}
bool Canvas::layer_move_target_matches() const {
    if(!layer_move_session_||!baseline_current()||before_->owner!=document||tool!="LYMV"
        ||layer_move_settings.target!=layer_move_session_->target)return false;
    const auto& session=*layer_move_session_;
    if(session.attached_before&&document->attached_temporary_generation()!=session.attached_generation)return false;
    if(session.transform!=document_to_viewport()||session.viewport_size!=size()
        ||session.phase!=layer_move_phase||session.phase_revision!=session.phase->revision)return false;
    const auto& original=before_->data;const auto& current=document->data;
    if(session.target==retas::LayerMoveTarget::Grid)
        return grid_visible&&document->grid.enabled&&session.grid_expected==document->grid
            &&original.base.width()==current.base.width()&&original.base.height()==current.base.height();
    if(session.target==retas::LayerMoveTarget::Guide)
        return guide_visible&&document->guide.enabled&&session.guide_expected==document->guide
            &&original.base.width()==current.base.width()&&original.base.height()==current.base.height();
    if(original.current_layer!=current.current_layer||original.layers.size()!=current.layers.size()
        ||original.base.width()!=current.base.width()||original.base.height()!=current.base.height())return false;
    for(std::size_t i=0;i<current.layers.size();++i){
        const auto& a=original.layers[i];const auto& b=current.layers[i];
        if(a.family!=b.family||a.opaque!=b.opaque||a.planes.size()!=b.planes.size()||a.current_plane!=b.current_plane)return false;
        for(int flag=0;flag<3;++flag)if(a.common.flags[flag]!=b.common.flags[flag])return false;
        for(std::size_t p=0;p<a.planes.size();++p){
            if(a.planes[p].family!=b.planes[p].family||a.planes[p].opaque!=b.planes[p].opaque)return false;
            for(int flag=0;flag<3;++flag)if(a.planes[p].common.flags[flag]!=b.planes[p].common.flags[flag])return false;
        }
    }
    return true;
}
bool Canvas::begin_layer_move(QPointF point,bool keyboard){
    if(!document_handoff_ready()||!document||!layer_move_phase||tool!="LYMV")return false;
    if(layer_move_settings.target==retas::LayerMoveTarget::Guide&&(!guide_visible||!document->guide.enabled))return false;
    if(layer_move_settings.target==retas::LayerMoveTarget::Grid&&(!grid_visible||!document->grid.enabled))return false;
    if(layer_move_settings.target==retas::LayerMoveTarget::SelectedLayers&&document->data.has_unrendered_content())
        throw std::invalid_argument("画稿含有尚未支持显示的对象，无法开始图层移动。");
    const auto settings=layer_move_settings;const auto phase=layer_move_phase;
    if(!settle_other_views(true)||tool!="LYMV"||layer_move_settings!=settings||layer_move_phase!=phase)return false;
    if(settings.target==retas::LayerMoveTarget::SelectedLayers&&(!settle_floating_content()
        ||tool!="LYMV"||layer_move_settings!=settings||layer_move_phase!=phase))return false;
    LayerMoveSession session;session.target=settings.target;
    if(session.target==retas::LayerMoveTarget::Grid){
        if(!grid_visible||!document->grid.enabled)return false;
        session.grid_before=document->grid;session.grid_expected=document->grid;
        auto candidate=document->grid;retas::move_grid(candidate,0,0);
    }else if(session.target==retas::LayerMoveTarget::Guide){
        if(!guide_visible||!document->guide.enabled)return false;
        session.guide_before=document->guide;session.guide_expected=document->guide;
        session.guide_generation=document->guide_generation();
        auto candidate=document->guide;retas::move_guide(candidate,0,0);
    }else{
        session.selected=retas::selected_move_layers(document->data);
        if(std::ranges::find(session.selected,std::size_t(document->data.current_layer))!=session.selected.end()){
            session.attached_before=document->attached_temporary_layers();session.attached_generation=document->attached_temporary_generation();
        }
    }
    bool eligible=false;
    for(const auto index:session.selected){
        const auto& layer=document->data.layers[index];if(!retas::layer_move_eligible(layer))continue;
        if((layer.family&0xf0000000)!=0x10000000&&!retas::vector_geometry_detail::owner(layer.family))throw std::invalid_argument("所选图层包含尚未支持移动的对象。");
        if(layer.common.width<=0||layer.common.height<=0)throw std::invalid_argument("所选图层尺寸无效。");
        eligible=true;
    }
    if(!eligible&&session.target==retas::LayerMoveTarget::SelectedLayers)return false;
    session.transform=document_to_viewport();session.viewport_size=size();session.drawable_origin=drawable_rect().topLeft();bool invertible=false;
    session.inverse=session.transform.inverted(&invertible);
    if(!invertible||!finite(session.transform)||!finite(session.inverse))throw std::invalid_argument("图层移动的视图无效。");
    session.native_viewport=native_viewport_projection();
    const auto raw=keyboard?layer_move_phase->point:retas::truncate_view_point(point.x(),point.y());
    (void)session.map(raw); // Reject an unrepresentable initial point before capture/history.
    auto baseline=GestureBaseline{document,document->state_generation(),document->data,document->region_selection_generation()};
    session.keyboard=keyboard;session.phase=layer_move_phase;
    session.phase->point=raw;session.phase_revision=++session.phase->revision;
    before_=std::move(baseline);layer_move_session_=std::move(session);drawing_=true;gesture_damage_={};++fill_session_serial_;
    if(!keyboard){
        const QPointer<Canvas> alive(this);const auto serial=fill_session_serial_;grabMouse();
        if(!alive||serial!=fill_session_serial_)return false;
        if(!layer_move_target_matches()){cancel_gesture();return false;}
    }
    return true;
}
void Canvas::move_layers(retas::ViewPoint point,bool constrain){
    if(!layer_move_target_matches())throw std::runtime_error("图层移动的目标或视图已改变，手势已取消。");
    auto& session=*layer_move_session_;const auto previous=session.phase->point;
    if(point==previous)return;
    const auto old=session.map(previous),next=session.map(point);
    int dx=integer(std::int64_t(next.x)-old.x),dy=integer(std::int64_t(next.y)-old.y);
    int axis=constrain&&!session.keyboard?session.axis:0;
    if(constrain&&!session.keyboard){
        if(!axis)axis=std::abs(std::int64_t(dy))<=std::abs(std::int64_t(dx))?1:2;
        if(axis==1)dy=0;else dx=0;
    }
    const bool grid=session.target==retas::LayerMoveTarget::Grid,guide=session.target==retas::LayerMoveTarget::Guide;
    const bool overlay=grid||guide;
    const auto old_bounds=overlay?QRect{}:bounds(document->data,session.selected);
    if(grid){retas::move_grid(document->grid,dx,dy);session.grid_expected=document->grid;}
    else if(guide){retas::move_guide(document->guide,dx,dy);session.guide_expected=document->guide;}
    else{retas::move_layer_targets(*document,session.selected,dx,dy);session.attached_generation=document->attached_temporary_generation();}
    session.axis=axis;session.changed=true;session.phase->point=point;session.phase_revision=++session.phase->revision;
    const auto damage=overlay?QRect{}:old_bounds.united(bounds(document->data,session.selected));
    gesture_damage_=gesture_damage_.united(damage);
    const QPointer<Canvas> alive(this);const auto notify=pixels_changed;const auto serial=fill_session_serial_;
    if(overlay)update();else refresh_region(damage);
    if(notify)try{notify(damage);}catch(...){if(alive&&fill_session_serial_==serial&&layer_move_session_)throw;}
}
void Canvas::finish_layer_move(){
    if(!layer_move_session_)return;
    if(!layer_move_target_matches())throw std::runtime_error("图层移动的目标或视图已改变，手势已取消。");
    const auto owner=document;const bool changed=layer_move_session_->changed;const auto damage=gesture_damage_;
    if(changed){
        if(layer_move_session_->grid_before)owner->commit_grid_move(layer_move_session_->grid_before->origin,"网格移动");
        else if(layer_move_session_->guide_before)owner->commit_guide_move(layer_move_session_->guide_before->origin,"参考线移动");
        else if(layer_move_session_->attached_before)owner->commit_layer_move(std::move(before_->data),*layer_move_session_->attached_before,"图层移动");
        else owner->commit_layer_move(std::move(before_->data),owner->attached_temporary_layers(),"图层移动",false);
    }
    before_.reset();layer_move_session_.reset();drawing_=false;gesture_damage_={};
    const QPointer<Canvas> alive(this);const auto notify=pixels_changed;const auto notify_changed=this->changed;
    const auto serial=fill_session_serial_;const auto report=error;
    const auto report_failure=[&](const std::exception& failure){if(alive&&report)try{report(QString::fromUtf8(failure.what()));}catch(...){};};
    if(QWidget::mouseGrabber()==this)releaseMouse();
    if(!alive||fill_session_serial_!=serial)return;
    if(changed&&notify)try{notify(damage);}catch(const std::exception& failure){report_failure(failure);}catch(...){}
    if(alive&&fill_session_serial_==serial&&changed&&notify_changed)
        try{notify_changed();}catch(const std::exception& failure){report_failure(failure);}catch(...){}
}
void Canvas::rollback_guide_move() noexcept{
    if(!before_||!layer_move_session_||!layer_move_session_->guide_before)return;
    auto& guide=before_->owner->guide;const auto& saved=*layer_move_session_->guide_before;
    if(guide.records.size()!=saved.records.size())return;
    guide.origin=saved.origin;
    for(std::size_t index=0;index<guide.records.size();++index)guide.records[index].position=saved.records[index].position;
}
bool Canvas::guide_move_owned() const noexcept{
    if(!before_||!layer_move_session_||!layer_move_session_->guide_before||!layer_move_session_->guide_expected)return false;
    const auto& owner=before_->owner;const auto& expected=*layer_move_session_->guide_expected;
    if(!owner||owner->guide_generation()!=layer_move_session_->guide_generation||owner->guide.origin!=expected.origin
        ||owner->guide.records.size()!=expected.records.size())return false;
    for(std::size_t index=0;index<expected.records.size();++index)
        if(owner->guide.records[index].position!=expected.records[index].position)return false;
    return true;
}
void Canvas::nudge_layers(QKeyEvent* event){
    if(layer_move_session_&&!layer_move_session_->keyboard)return;
    if(!layer_move_session_){
        const QPointer<Canvas> alive(this);
        if(!settle_for_edit()||!alive)return;
        if(!begin_layer_move({},true))return;
    }
    const int step=event->modifiers()&Qt::ShiftModifier?10:1;
    const auto previous=layer_move_session_->phase->point;int dx=0,dy=0;
    switch(event->key()){
    case Qt::Key_Left:dx=-step;break;case Qt::Key_Right:dx=step;break;
    case Qt::Key_Up:dy=-step;break;case Qt::Key_Down:dy=step;break;
    default:return;
    }
    move_layers({integer(std::int64_t(previous.x)+dx),integer(std::int64_t(previous.y)+dy)},false);
}
}
