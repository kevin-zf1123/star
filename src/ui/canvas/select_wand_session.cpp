#include "canvas.hpp"
#include <QPointer>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace paintman {
namespace {struct WandNoSolve final {};}
void Canvas::begin_wand(QPointF point,Qt::KeyboardModifiers modifiers){
    if(!document||tool!="SLWD"||drawing_)return;
    // Query and rewrite capability remain separate, including for a click that
    // would lower to shared move state. No raster-paint busy gate is borrowed.
    if(!retas::can_select_wand_native(document->data))throw std::runtime_error("当前目标不允许使用魔棒选择。");
    if(!retas::can_select_wand(document->data))throw std::runtime_error("魔棒需要可解码的选择目标。");
    const QPointer<Canvas> alive(this);
    begin_lasso(point,modifiers); // Only the shared state-4 move branch admits SLWD.
    if(!alive||!document||tool!="SLWD"||lasso_session_||drawing_)return;
    const auto owner=document;const auto settings=select_wand_settings;const bool metric=select_wand_metric;
    const auto viewport=document_to_viewport();const auto dimensions=size();const auto serial=fill_session_serial_;
    const auto generation=owner->state_generation(),selection_generation=owner->region_selection_generation();
    const auto selected=owner->region_selection;
    int mode=settings.create_type;
    if(selected.active()){
        if(modifiers&Qt::ShiftModifier)mode=modifiers&Qt::AltModifier?3:1;
        else if(modifiers&Qt::AltModifier)mode=2;
    }
    if(mode<0||mode>3)throw std::invalid_argument("魔棒选择组合方式无效。");
    auto doc_point=document_point(point);
    if(const auto native=native_viewport_projection()){
        const auto local=point-QPointF(drawable_rect().topLeft());
        const auto mapped=native->layer_move_mapper().map_continuous({local.x(),local.y()});doc_point={mapped.x,mapped.y};
    }
    if(!std::isfinite(doc_point.x())||!std::isfinite(doc_point.y()))throw std::invalid_argument("魔棒坐标无效。");
    const auto matches=[&]{return alive&&document==owner&&tool=="SLWD"&&fill_session_serial_==serial
        &&owner->state_generation()==generation&&owner->region_selection_generation()==selection_generation&&owner->region_selection==selected
        &&document_to_viewport()==viewport&&size()==dimensions;};
    const bool materializing=owner->has_floating_selection();
    try{
        owner->edit_region_selection("魔棒选择",[&](const retas::DocumentData& data,const retas::RegionSelection& carrier){
            if(!matches())throw std::runtime_error("魔棒选择期间画稿或选区已改变。");
            const auto result=retas::solve_selection_wand(data,carrier,{doc_point.x(),doc_point.y()},settings,metric);
            if(!result.handled)throw std::runtime_error(result.error);
            if(result.cancelled||!result.solved)throw WandNoSolve{};
            if(!result.mask)throw std::runtime_error("魔棒求解未返回选区遮罩。");
            if(!matches())throw std::runtime_error("魔棒选择期间画稿或选区已改变。");
            return retas::combine_selection_mask(carrier,static_cast<retas::SelectionCombine>(mode),data.base.width(),data.base.height(),
                result.bounds,*result.mask); // Native ShrinkType argument is zero.
        });
    }catch(const WandNoSolve&){return;}
    const auto notify=changed;const auto report=error;
    Canvas::redraw_selection_views(owner);
    if(materializing){
        try{Canvas::refresh_content_views(owner);}catch(const std::exception& e){if(alive&&report)try{report(QString::fromUtf8(e.what()));}catch(...){}}
        return;
    }
    if(!alive||document!=owner||tool!="SLWD"||fill_session_serial_!=serial||!document_handoff_ready())return;
    if(notify)try{notify();}catch(const std::exception& e){if(alive&&report)try{report(QString::fromUtf8(e.what()));}catch(...){}}catch(...){}
}
struct Canvas::WandNudgeSession {
    std::string tool;
    std::shared_ptr<retas::Document> owner;
    std::uint64_t generation{},selection_generation{},floating_generation{};
    retas::RegionSelection selection;
    std::shared_ptr<const retas::FloatingSelection> floating;
    QTransform viewport;
    bool moving_image{};
    bool owns(const std::shared_ptr<retas::Document>& document) const {
        return owner==document&&owner->state_generation()==generation&&owner->region_selection_generation()==selection_generation
            &&owner->region_selection==selection&&owner->floating_selection_generation()==floating_generation
            &&owner->floating_selection()==floating;
    }
    bool current(const std::shared_ptr<retas::Document>& document,const QTransform& transform) const {
        return owns(document)&&viewport==transform;
    }
    void capture(){generation=owner->state_generation();selection_generation=owner->region_selection_generation();selection=owner->region_selection;
        floating_generation=owner->floating_selection_generation();floating=owner->floating_selection();}
};
void Canvas::finish_wand_nudge(){
    const auto session=std::move(wand_nudge_session_);wand_nudge_session_.reset();
    // View changes invalidate further movement, but do not transfer ownership
    // of the pending selection. Release/destruction must still normalize it.
    if(!session||!session->owns(document))return;
    auto selected=session->selection;
    // sub_568CE0 -> sub_568C50 closes the pending-arrow group, preserving
    // Rectangle state 2 and normalizing every other active state to mask 3.
    if(selected.state!=retas::SelectionLayerState::Rectangle){selected.state=retas::SelectionLayerState::Mask;session->owner->set_region_selection(std::move(selected));}
    Canvas::redraw_selection_views(session->owner);
}
void Canvas::nudge_wand(int dx,int dy){
    if(!document||(tool!="SLWD"&&tool!="SLTR"&&tool!="SLRC"&&tool!="SLLA")||(!dx&&!dy))return;
    const auto tag=tool;
    if(drawing_||lasso_session_)return; // Held pointer pump owns its session.
    const QPointer<Canvas> alive(this);
    if(wand_nudge_session_&&(wand_nudge_session_->tool!=tag||!wand_nudge_session_->current(document,document_to_viewport()))){
        finish_wand_nudge();throw std::runtime_error("方向键移动期间画稿或选区已改变，已保留新的状态。");
    }
    if(!wand_nudge_session_){
        if(!document->region_selection.active())return;
        if(!settle_other_views()||!alive||!document||tool!=tag||!document->region_selection.active())return;
    }
    const auto transform=document_to_viewport();
    const auto delta=retas::selection_nudge_delta(dx,dy,selection_view_degrees_,selection_view_mirror_x_,selection_view_mirror_y_);
    dx=delta[0];dy=delta[1];
    const bool first=!wand_nudge_session_;
    auto session=first?std::make_shared<WandNudgeSession>():wand_nudge_session_;
    if(first){session->tool=tag;session->owner=document;session->viewport=transform;session->capture();}
    const auto owner=session->owner;auto staged=*owner;
    if(first){
        session->moving_image=(tag=="SLTR"?select_trace_settings.move_image:tag=="SLRC"?select_rect_settings.move_image:tag=="SLLA"?select_lasso_settings.move_image:select_wand_settings.move_image)||staged.has_floating_selection();
        if(session->moving_image)session->moving_image=staged.begin_floating_selection_move("方向键移动");
        else staged.select_region(staged.region_selection,"方向键移动");
    }
    if(session->moving_image)staged.move_floating_selection(dx,dy);
    else staged.set_region_selection(retas::move_selection(staged.region_selection,staged.data.base.width(),staged.data.base.height(),dx,dy));
    const QRect damage(0,0,staged.data.base.width(),staged.data.base.height());
    std::optional<PreviewCandidate> preview;
    if(session->moving_image){preview=prepare_preview_data(owner,staged.data,staged.floating_selection(),damage,color_check_);prepare_preview_write(*preview);}
    if(!alive||tool!=tag||!session->current(document,document_to_viewport()))throw std::runtime_error("准备方向键移动期间画稿已改变。");
    // One history item at the first key press; repeats only move the staged
    // selection/floating delta. Preflight failure never truncates live redo.
    static_assert(std::is_nothrow_swappable_v<retas::Document>);std::swap(*owner,staged);
    if(preview){publish_preview(std::move(*preview),true);rendered_pixels+=std::uint64_t(damage.width())*damage.height();}
    session->capture();wand_nudge_session_=session;
    const auto notify=changed;const auto notify_pixels=pixels_changed;const auto report=error;
    const auto current=[&]{return alive&&tool==tag&&wand_nudge_session_==session&&session->current(document,document_to_viewport());};
    Canvas::redraw_selection_views(owner);
    if(session->moving_image){
        try{Canvas::refresh_content_region_views(owner,damage,this);}catch(const std::exception& e){if(alive&&report)try{report(QString::fromUtf8(e.what()));}catch(...){}}
        if(!current())return;
        if(notify_pixels)try{notify_pixels(damage);}catch(const std::exception& e){if(alive&&report)try{report(QString::fromUtf8(e.what()));}catch(...){}}catch(...){}
    }
    if(!current())return;
    if(notify)try{notify();}catch(const std::exception& e){if(alive&&report)try{report(QString::fromUtf8(e.what()));}catch(...){}}catch(...){}
}

}
