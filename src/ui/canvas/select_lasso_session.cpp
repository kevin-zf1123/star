#include "canvas.hpp"
#include "retas/mask_geometry.hpp"
#include "retas/numeric.hpp"
#include <QPointer>
#include <QPainter>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace paintman {
namespace {
QRect floating_frame(const retas::FloatingSelection& floating,int width,int height){
    const auto& frame=floating.tight_bounds;
    const auto left=std::clamp<std::int64_t>(std::int64_t(frame.x)+floating.delta[0],0,width);
    const auto top=std::clamp<std::int64_t>(std::int64_t(frame.y)+floating.delta[1],0,height);
    const auto right=std::clamp<std::int64_t>(std::int64_t(frame.x)+floating.delta[0]+std::max(0,frame.width),0,width);
    const auto bottom=std::clamp<std::int64_t>(std::int64_t(frame.y)+floating.delta[1]+std::max(0,frame.height),0,height);
    return right>left&&bottom>top?QRect(int(left),int(top),int(right-left),int(bottom-top)):QRect{};
}
}
void Canvas::paint_region_selection(QPainter& painter){
    const auto& selection=document->region_selection;
    const bool masked=selection.state==retas::SelectionLayerState::Mask||selection.state==retas::SelectionLayerState::VectorIndicated;
    if(!selection.active()||!masked||!selection.mask){
        selection_outline_key_.reset();selection_outline_=QImage();
        if(!selection.active()||masked)return;
        QPen pen(Qt::black,1,Qt::DashLine);pen.setCosmetic(true);painter.setPen(pen);painter.setBrush(Qt::NoBrush);
        const auto bounds=selection.document_bounds();painter.drawRect(QRectF(bounds.x,bounds.y,bounds.width,bounds.height));return;
    }
    const auto viewport=drawable_rect();const auto transform=document_to_viewport();
    if(!selection_outline_key_||*selection_outline_key_!=selection||selection_outline_view_!=transform||selection_outline_viewport_!=viewport){
        // Render the visible boundary at display resolution. Fragmented or very
        // large physical masks cannot allocate a path per source-pixel edge.
        // Extremely large logical windows use a coarser display-only grid.
        selection_outline_key_.reset();selection_outline_=QImage();
        if(viewport.isEmpty())return;
        const int step=std::max(1,int(std::ceil(std::sqrt(double(viewport.width())*viewport.height()/(4.0*1024*1024)))));
        const int width=(viewport.width()+step-1)/step,height=(viewport.height()+step-1)/step;
        QImage coverage(width+2,height+2,QImage::Format_Grayscale8),outline(width,height,QImage::Format_ARGB32_Premultiplied);
        if(coverage.isNull()||outline.isNull())return;outline.fill(Qt::transparent);
        const auto inverse=transform.inverted();
        for(int y=0;y<height+2;++y){auto* row=coverage.scanLine(y);for(int x=0;x<width+2;++x){
            const auto point=inverse.map(QPointF(viewport.x()+(x-.5)*step,viewport.y()+(y-.5)*step))-QPointF(selection.origin[0],selection.origin[1]);
            const auto xx=std::floor(point.x()),yy=std::floor(point.y());
            row[x]=xx>=0&&yy>=0&&xx<selection.mask->width()&&yy<selection.mask->height()&&selection.contains_local(int(xx),int(yy));
        }}
        for(int y=0;y<height;++y){auto* out=reinterpret_cast<QRgb*>(outline.scanLine(y));const auto* row=coverage.constScanLine(y+1);
            const auto* above=coverage.constScanLine(y);const auto* below=coverage.constScanLine(y+2);
            for(int x=0;x<width;++x)if(row[x+1]&&(!row[x]||!row[x+2]||!above[x+1]||!below[x+1]))out[x]=((x+y)/4)%2?qRgba(255,255,255,255):qRgba(0,0,0,255);
        }
        selection_outline_=std::move(outline);selection_outline_key_=selection;selection_outline_view_=transform;selection_outline_viewport_=viewport;
    }
    painter.save();painter.resetTransform();painter.drawImage(viewport,selection_outline_);painter.restore();
}
bool Canvas::lasso_target_matches() const {
    if(!lasso_session_||tool!=lasso_session_->tool||!document)return false;
    const auto& session=*lasso_session_;
    return document==session.owner&&document->state_generation()==session.generation
        &&document->region_selection_generation()==session.selection_generation&&document->region_selection==session.selection
        &&(!session.moving_image||(document->floating_selection()==session.floating&&document->floating_selection_generation()==session.floating_generation))
        &&document->data.base.width()==session.page_width&&document->data.base.height()==session.page_height&&document->data.base.dpi==session.dpi
        &&document_to_viewport()==session.viewport&&size()==session.viewport_size;
}
bool Canvas::lasso_owns_selection() const noexcept {
    if(!lasso_session_)return false;const auto& session=*lasso_session_;
    return session.owner&&session.owner->region_selection_generation()==session.selection_generation
        &&session.owner->region_selection==session.selection
        &&(!session.moving_image||(session.owner->state_generation()==session.generation&&session.owner->floating_selection()==session.floating
            &&session.owner->floating_selection_generation()==session.floating_generation));
}
void Canvas::end_lasso_move() noexcept {
    if(!lasso_session_||!lasso_session_->moving||!lasso_owns_selection())return;
    auto& session=*lasso_session_;auto selected=session.selection;
    if(selected.state!=retas::SelectionLayerState::Rectangle)selected.state=retas::SelectionLayerState::Mask;
    session.owner->set_region_selection(std::move(selected));session.selection=session.owner->region_selection;
    session.selection_generation=session.owner->region_selection_generation();redraw_selection_views(session.owner);
}
void Canvas::move_lasso_selection(QPointF raw,Qt::KeyboardModifiers modifiers,bool final){
    if(!lasso_target_matches())throw std::runtime_error("移动期间选区或视图已改变，已保留新的状态。");
    auto& session=*lasso_session_;const auto owner=session.owner;
    const QPointer<Canvas> alive(this);const auto notify=changed;const auto notify_pixels=pixels_changed;const auto report=error;
    const bool moving_image=session.moving_image;
    if(!std::isfinite(raw.x())||!std::isfinite(raw.y()))throw std::invalid_argument("选区移动坐标无效。");
    if(!session.shift_latched&&(modifiers&Qt::ShiftModifier)){const auto delta=raw-session.move_anchor;
        if(std::abs(delta.x())>=std::abs(delta.y()))raw.setY(session.move_anchor.y());else raw.setX(session.move_anchor.x());}
    if(!final&&retas::numeric_detail::native_point_axis_matches(session.move_previous.x(),raw.x())&&
       retas::numeric_detail::native_point_axis_matches(session.move_previous.y(),raw.y()))return;
    const auto map=[&](QPointF point){
        retas::ContinuousViewPoint mapped;
        if(session.move_mapper){const auto local=point-QPointF(session.drawable_origin);mapped=session.move_mapper->map_continuous({local.x(),local.y()});}
        else {const auto local=session.viewport.inverted().map(point);mapped={local.x(),local.y()};}
        const auto x=retas::legacy_rt_double_to_int(mapped.x),y=retas::legacy_rt_double_to_int(mapped.y);
        if(!x||!y)throw std::invalid_argument("选区移动映射超出支持范围。");return retas::ViewPoint{*x,*y};
    };
    const auto previous=map(session.move_previous),current=map(raw);
    const auto dx=std::int64_t(current.x)-previous.x,dy=std::int64_t(current.y)-previous.y;
    if(dx<std::numeric_limits<int>::min()||dx>std::numeric_limits<int>::max()||dy<std::numeric_limits<int>::min()||dy>std::numeric_limits<int>::max())
        throw std::invalid_argument("选区移动距离超出支持范围。");
    QRect damage;
    if(moving_image){
        const auto old_frame=floating_frame(*session.floating,session.page_width,session.page_height);PreviewCandidate preview;
        owner->move_floating_selection(int(dx),int(dy),[&](const retas::DocumentData& data,std::shared_ptr<const retas::FloatingSelection> floating){
            damage=old_frame.united(floating_frame(*floating,session.page_width,session.page_height));
            preview=prepare_preview_data(owner,data,std::move(floating),damage,color_check_);prepare_preview_write(preview);
        });
        publish_preview(std::move(preview),false);rendered_pixels+=std::uint64_t(damage.width())*damage.height();
        session.floating=owner->floating_selection();session.floating_generation=owner->floating_selection_generation();session.generation=owner->state_generation();
    }else{
        auto selected=retas::move_selection(session.selection,session.page_width,session.page_height,int(dx),int(dy));owner->set_region_selection(std::move(selected));
    }
    session.selection=owner->region_selection;session.selection_generation=owner->region_selection_generation();session.move_previous=raw;
    if(moving_image)refresh_content_region_views(owner,damage,this);
    const auto serial=final?fill_session_serial_+1:fill_session_serial_;
    if(final){end_lasso_move();lasso_session_.reset();drawing_=false;++fill_session_serial_;}
    const auto generation=owner->state_generation(),selection_generation=owner->region_selection_generation();const auto floating=owner->floating_selection();
    if(final&&QWidget::mouseGrabber()==this)releaseMouse();
    Canvas::redraw_selection_views(owner);
    const auto valid=[&]{return alive&&fill_session_serial_==serial&&document==owner&&owner->state_generation()==generation
        &&owner->region_selection_generation()==selection_generation&&owner->floating_selection()==floating&&(final?document_handoff_ready():lasso_target_matches());};
    if(!valid())return;
    if(moving_image&&notify_pixels)try{notify_pixels(damage);}catch(const std::exception& e){if(alive&&report)try{report(QString::fromUtf8(e.what()));}catch(...){}}catch(...){}
    if(!valid())return;
    if(notify)try{notify();}catch(const std::exception& e){if(alive&&report)try{report(QString::fromUtf8(e.what()));}catch(...){}}catch(...){}
}
void Canvas::refresh_lasso_mode(Qt::KeyboardModifiers modifiers){
    auto& session=*lasso_session_;
    const bool alt=modifiers&Qt::AltModifier;
    if(!alt)session.alt_latched=false;
    session.freehand=(select_lasso_settings.lasso!=0)^(!session.alt_latched&&alt);
}
QPointF Canvas::lasso_point(QPointF raw,Qt::KeyboardModifiers modifiers) const {
    if(!std::isfinite(raw.x())||!std::isfinite(raw.y()))throw std::invalid_argument("套索输入坐标无效。");
    const auto& session=*lasso_session_;auto point=session.viewport.inverted().map(raw);
    const bool angle_constrained=!session.points.empty()&&!session.shift_latched&&(modifiers&Qt::ShiftModifier);
    if(!angle_constrained)if(const auto hit=snap_client_point(raw))point=*hit;
    const double half=!session.freehand&&(int(1.0/zoom_)%2)?0.5:0.0;
    auto normalized=session.viewport.map(QPointF(std::floor(point.x())+half,std::floor(point.y())+half));
    if(!session.points.empty()&&!session.shift_latched&&(modifiers&Qt::ShiftModifier)){
        const auto anchor=session.points.back(),delta=normalized-anchor;const auto length=std::hypot(delta.x(),delta.y());
        if(!std::isfinite(length))throw std::invalid_argument("套索输入范围无效。");
        if(length>0){
            double angle;
            if(delta.x()!=0){angle=std::atan(delta.y()/delta.x())*double(57.295776f);if(delta.x()<0)angle+=180;else if(angle<0)angle+=360;}
            else angle=delta.y()>=0?90:270;
            const int sector=45*(int(angle+22.5)/45);
            if(sector==0)normalized=anchor+QPointF(length,0);
            else if(sector==90)normalized=anchor+QPointF(0,length);
            else if(sector==180)normalized=anchor-QPointF(length,0);
            else if(sector==270)normalized=anchor-QPointF(0,length);
            else {const auto radians=double(sector)*double(0.017453292f);
                normalized=anchor+QPointF(std::trunc(std::cos(radians)*length),std::trunc(std::sin(radians)*length));}
        }
    }
    if(!std::isfinite(normalized.x())||!std::isfinite(normalized.y()))throw std::invalid_argument("套索输入范围无效。");
    return normalized;
}
bool Canvas::append_lasso_point(QPointF point,Qt::KeyboardModifiers modifiers,bool close_near_start){
    auto& session=*lasso_session_;const auto normalized=lasso_point(point,modifiers);session.tip=normalized;
    if(!session.points.empty()){
        const auto previous=session.points.back();
        if(retas::numeric_detail::native_point_axis_matches(previous.x(),normalized.x())&&
           retas::numeric_detail::native_point_axis_matches(previous.y(),normalized.y())){update();return true;}
        if(close_near_start){const auto first=normalized-session.points.front();if(std::hypot(first.x(),first.y())<=8.0)return false;}
    }
    session.points.push_back(normalized);update();return true;
}
void Canvas::begin_lasso(QPointF point,Qt::KeyboardModifiers modifiers,bool double_click,bool settled){
    if(lasso_session_){
        if(!lasso_target_matches())throw std::runtime_error("选择期间画稿、选区或视图已改变，已保留新的状态。");
        if(lasso_session_->moving)return;
        refresh_lasso_mode(modifiers);lasso_session_->pointer_down=true;
        if(double_click||!append_lasso_point(point,modifiers,!lasso_session_->freehand))commit_lasso();
        return;
    }
    if(!document||(tool!="SLLA"&&tool!="SLWD"&&tool!="SLTR"&&tool!="SLRC")||drawing_)return;
    if((!settled&&!settle_other_views())||!document||(tool!="SLLA"&&tool!="SLWD"&&tool!="SLTR"&&tool!="SLRC")||drawing_)return;
    auto settings=select_lasso_settings;
    if(tool=="SLWD"){
        settings={};settings.create_type=select_wand_settings.create_type;settings.move_image=select_wand_settings.move_image;
    }
    if(tool=="SLTR"){settings={};settings.create_type=select_trace_settings.create_type;settings.move_image=select_trace_settings.move_image;}
    if(tool=="SLRC"){settings={};settings.create_type=select_rect_settings.create_type;settings.move_image=select_rect_settings.move_image;}
    if(settings.create_type<0||settings.create_type>3)throw std::invalid_argument("套索选择组合方式无效。");
    if(settings.validation_mode<0||settings.validation_mode>3)throw std::invalid_argument("套索选择类型无效。");
    const auto& selection=document->region_selection;
    int mode=settings.create_type;const bool active=selection.active();
    if(active){if(modifiers&Qt::ShiftModifier)mode=modifiers&Qt::AltModifier?3:1;else if(modifiers&Qt::AltModifier)mode=2;}
    const auto native=native_viewport_projection();
    auto doc_point=document_point(point);
    if(native){const auto local=point-QPointF(drawable_rect().topLeft());const auto mapped=native->layer_move_mapper().map_continuous({local.x(),local.y()});doc_point={mapped.x,mapped.y};}
    if(!std::isfinite(doc_point.x())||!std::isfinite(doc_point.y())||doc_point.x()<std::numeric_limits<int>::min()||doc_point.x()>std::numeric_limits<int>::max()
        ||doc_point.y()<std::numeric_limits<int>::min()||doc_point.y()>std::numeric_limits<int>::max())throw std::invalid_argument("套索输入坐标超出支持范围。");
    const auto hit=doc_point-QPointF(selection.origin[0],selection.origin[1]);
    const bool hit_representable=hit.x()>=std::numeric_limits<int>::min()&&hit.x()<=std::numeric_limits<int>::max()
        &&hit.y()>=std::numeric_limits<int>::min()&&hit.y()<=std::numeric_limits<int>::max();
    const bool moving=mode==0&&hit_representable&&selection.contains_local(int(hit.x()),int(hit.y()));
    // SLWD shares only state-4 selection/image movement. Its other states
    // return to the independent explicit-surface click solver, never a polygon.
    if((tool=="SLWD"||tool=="SLTR"||tool=="SLRC")&&!moving)return;
    const QPointer<Canvas> alive(this);const auto notify=changed;const auto notify_pixels=pixels_changed;const auto report=error;
    LassoSession session;session.tool=tool;session.owner=document;session.generation=document->state_generation();session.selection_generation=document->region_selection_generation();
    session.selection=selection;session.settings=settings;session.combine=static_cast<retas::SelectionCombine>(mode);
    session.page_width=document->data.base.width();session.page_height=document->data.base.height();session.dpi=document->data.base.dpi;
    (void)retas::selection_carrier_size(selection,session.page_width,session.page_height);
    if(!std::isfinite(session.dpi)||session.dpi<=0)throw std::invalid_argument("选区分辨率无效。");
    session.viewport=document_to_viewport();session.viewport_size=size();session.pointer_down=true;session.moving=moving;
    if(moving){
        if(native)session.move_mapper=native->layer_move_mapper();
        if(settings.move_image||session.owner->has_floating_selection()){
            PreviewCandidate preview;const QRect page(0,0,session.page_width,session.page_height);
            session.moving_image=session.owner->begin_floating_selection_move("移动图像",[&](const retas::DocumentData& data,std::shared_ptr<const retas::FloatingSelection> floating){
                preview=prepare_preview_data(session.owner,data,std::move(floating),page,color_check_);
            });
            if(session.moving_image){publish_preview(std::move(preview),true);rendered_pixels+=std::uint64_t(page.width())*page.height();
                session.floating=session.owner->floating_selection();session.floating_generation=session.owner->floating_selection_generation();}
        }else{
        auto initial=session.selection;const auto carrier=retas::selection_carrier_size(initial,session.page_width,session.page_height);
        initial.carrier_size=carrier;
        if(initial.state==retas::SelectionLayerState::FullPlane&&!initial.mask){
            auto mask=std::make_shared<retas::BinaryMask>(carrier[0],carrier[1]);const auto r=initial.bounds;
            const int left=int(std::clamp<std::int64_t>(r.x,0,carrier[0])),top=int(std::clamp<std::int64_t>(r.y,0,carrier[1]));
            const int right=int(std::clamp<std::int64_t>(std::int64_t(r.x)+std::max(0,r.width),left,carrier[0]));
            const int bottom=int(std::clamp<std::int64_t>(std::int64_t(r.y)+std::max(0,r.height),top,carrier[1]));
            for(int y=top;y<bottom;++y)for(int x=left;x<right;++x)mask->set(x,y);initial.mask=std::move(mask);
        }
        session.owner->select_region(std::move(initial),"移动选区");
        }
        session.selection=session.owner->region_selection;
        session.generation=session.owner->state_generation();session.selection_generation=session.owner->region_selection_generation();
        session.move_anchor=session.move_previous=point;session.drawable_origin=drawable_rect().topLeft();
    }
    session.shift_latched=active&&(modifiers&Qt::ShiftModifier);session.alt_latched=active&&(modifiers&Qt::AltModifier);
    lasso_session_=std::move(session);++fill_session_serial_;drawing_=true;gesture_damage_={};
    refresh_lasso_mode(modifiers);if(!moving)append_lasso_point(point,modifiers,false);
    const auto owner=document;const auto serial=fill_session_serial_;const bool moving_image=lasso_session_->moving_image;
    const QRect damage(0,0,lasso_session_->page_width,lasso_session_->page_height);
    if(moving_image)refresh_content_region_views(owner,damage,this);
    grabMouse();
    const auto valid=[&]{return alive&&fill_session_serial_==serial&&lasso_target_matches();};
    if(moving&&valid()&&moving_image&&notify_pixels)try{notify_pixels(damage);}catch(const std::exception& e){if(alive&&report)try{report(QString::fromUtf8(e.what()));}catch(...){}}catch(...){}
    if(moving&&valid()&&notify)try{notify();}catch(const std::exception& e){if(alive&&report)try{report(QString::fromUtf8(e.what()));}catch(...){}}catch(...){}
}
void Canvas::move_lasso(QPointF point,Qt::KeyboardModifiers modifiers){
    if(lasso_session_&&lasso_session_->moving){move_lasso_selection(point,modifiers,false);return;}
    if(!lasso_target_matches())throw std::runtime_error("选择期间画稿、选区或视图已改变，已保留新的状态。");
    if(lasso_session_->pointer_down){
        refresh_lasso_mode(modifiers);
        if(lasso_session_->freehand)append_lasso_point(point,modifiers,false);
        else {lasso_session_->tip=lasso_point(point,modifiers);update();}
    }else{
        // Native retained-capture hover consumes the old helper kind before
        // refreshing live provider/Alt state. A subsequent sampled hover closes
        // the retained ring without appending the hovering cursor.
        if(lasso_session_->freehand){commit_lasso();return;}
        lasso_session_->tip=lasso_point(point,modifiers);update();refresh_lasso_mode(modifiers);
    }
}
void Canvas::finish_lasso(QPointF point,Qt::KeyboardModifiers modifiers){
    if(lasso_session_&&lasso_session_->moving){move_lasso_selection(point,modifiers,true);return;}
    if(!lasso_target_matches())throw std::runtime_error("选择期间画稿、选区或视图已改变，已保留新的状态。");
    // Qt may deliver the terminal point only in its release event.
    refresh_lasso_mode(modifiers);lasso_session_->pointer_down=false;
    if(lasso_session_->freehand){append_lasso_point(point,modifiers,false);commit_lasso();}
}
void Canvas::back_lasso_point(){
    if(lasso_session_&&lasso_session_->moving)return;
    if(!lasso_target_matches())throw std::runtime_error("选择期间画稿、选区或视图已改变，已保留新的状态。");
    if(lasso_session_->points.size()<=1){cancel_gesture();return;}
    lasso_session_->points.pop_back();update();
}
void Canvas::commit_lasso(){
    if(!lasso_target_matches())throw std::runtime_error("选择期间画稿、选区或视图已改变，已保留新的状态。");
    const auto& session=*lasso_session_;
    if(session.points.size()<3){cancel_gesture();return;}
    const auto owner=session.owner;const auto carrier=retas::selection_carrier_size(session.selection,session.page_width,session.page_height);
    const bool materializing=owner->has_floating_selection();
    owner->edit_region_selection("套索选择",[&](const retas::DocumentData& settled,const retas::RegionSelection& previous){
        retas::BinaryMask mask(carrier[0],carrier[1]);std::vector<retas::MaskPoint> points;points.reserve(session.points.size());
        const auto inverse=session.viewport.inverted();
        std::int64_t left=std::numeric_limits<int>::max(),top=left,right=std::numeric_limits<int>::min(),bottom=right;
        for(const auto& sample:session.points){
            const auto local=inverse.map(sample)-QPointF(session.selection.origin[0],session.selection.origin[1]);
            if(!std::isfinite(local.x())||!std::isfinite(local.y())||local.x()<std::numeric_limits<int>::min()||local.x()>std::numeric_limits<int>::max()
                ||local.y()<std::numeric_limits<int>::min()||local.y()>std::numeric_limits<int>::max())throw std::invalid_argument("套索坐标超出支持范围。");
            const int x=int(local.x()),y=int(local.y());points.push_back({x,y});left=std::min(left,std::int64_t(x));top=std::min(top,std::int64_t(y));
            right=std::max(right,std::int64_t(x)+1);bottom=std::max(bottom,std::int64_t(y)+1);
        }
        if(right-left>std::numeric_limits<int>::max()||bottom-top>std::numeric_limits<int>::max())throw std::invalid_argument("套索范围过大。");
        retas::mask_polygon(mask,points,INT64_MAX,retas::PolygonEdgeMode::HalfOpen);
        retas::SelectionMaskValidator validate;
        if(session.settings.validation_mode)validate=[&](retas::Rect& bounds,retas::BinaryMask& source){
            return retas::validate_selection_mask(settled,previous,session.settings.validation_mode,bounds,source);
        };
        return retas::combine_selection_mask(previous,session.combine,session.page_width,session.page_height,
            {int(left),int(top),int(right-left),int(bottom-top)},mask,validate);
    });
    const QPointer<Canvas> alive(this);const auto notify=changed;const auto report=error;
    lasso_session_.reset();drawing_=false;const auto serial=++fill_session_serial_;
    if(QWidget::mouseGrabber()==this)releaseMouse();
    Canvas::redraw_selection_views(owner);
    if(materializing){
        // Publication is terminal: refresh current pixels in every surviving
        // owner view, including this source. Callbacks may start a new session.
        try{Canvas::refresh_content_views(owner);}
        catch(const std::exception& e){if(alive&&report)try{report(QString::fromUtf8(e.what()));}catch(...){}}catch(...){}
        return;
    }
    if(!alive||fill_session_serial_!=serial||document!=owner||!document_handoff_ready())return;
    if(notify)try{notify();}catch(const std::exception& e){if(alive&&report)try{report(QString::fromUtf8(e.what()));}catch(...){}}catch(...){}
}
}
