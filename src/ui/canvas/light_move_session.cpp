#include "canvas.hpp"
#include "../panels/light_table.hpp"
#include <QPainter>
#include <QPointer>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace paintman {
struct Canvas::LightMoveSession {
    std::shared_ptr<LightTableModel> model;
    std::shared_ptr<retas::Document> owner;
    std::uint64_t revision{},generation{};
    QTransform viewport,delta;
    QSize size;
    QPointF start,previous,center,set_center,pan;
    double zoom{},ratio{1};int angle{},mode{4};bool group{},moved{};
    std::vector<std::pair<std::uint64_t,LightTableTransform>> transforms;
    std::vector<QPolygonF> quads;
    QRectF bounds;
};
namespace {
std::vector<QPointF> corners(QRectF r){return {r.topLeft(),r.topRight(),r.bottomRight(),r.bottomLeft()};}
bool near(QPointF a,QPointF b,double radius){return std::hypot(a.x()-b.x(),a.y()-b.y())<=radius;}
}
void Canvas::begin_light_move(QPointF point){
    if(!document||!light_table_model||!document_handoff_ready())return;
    auto s=std::make_shared<LightMoveSession>();s->model=light_table_model;s->owner=document;s->generation=document->state_generation();
    const auto* set=s->model->current_set();if(!set||set->entries.empty())return;
    s->group=s->model->selected_entries().empty();s->set_center=set->center_at(document->data.base.dpi);s->revision=s->model->revision();
    s->viewport=document_to_viewport();s->size=size();s->zoom=zoom_;s->pan=pan_;s->start=s->previous=document_point(point);
    const auto rendered=s->model->alignment_quads(LightTableGeometry::from_document(document->data,bool(document->data.original)));
    for(const auto& [id,quad]:rendered){const auto* entry=s->model->entry(id);if(!entry||(!s->group&&!entry->selected))continue;
        s->transforms.emplace_back(id,entry->transform.at_dpi(document->data.base.dpi));
        s->quads.push_back(quad);s->bounds=s->bounds.isNull()?quad.boundingRect():s->bounds.united(quad.boundingRect());
    }
    if(s->quads.empty())return;
    const auto alignment=LightTableGeometry::from_document(document->data,bool(document->data.original)).continuous_center_at(document->data.base.dpi)+s->set_center;
    s->center=s->group?alignment:s->bounds.center();const double radius=7/std::max(0.01,zoom_);const auto local=s->start;
    if(near(local,alignment,radius))s->mode=17;
    else {bool hit=false;auto pts=corners(s->bounds);
        for(int i=0;i<4;++i)if(near(local,pts[i],radius)){s->mode=5+i;hit=true;break;}
        if(!hit){
            const auto ring=s->bounds.adjusted(-radius*2,-radius*2,radius*2,radius*2);
            const std::vector<QPointF> handles{ring.topLeft(),{ring.center().x(),ring.top()},ring.topRight(),{ring.right(),ring.center().y()},ring.bottomRight(),{ring.center().x(),ring.bottom()},ring.bottomLeft(),{ring.left(),ring.center().y()}};
            for(int i=0;i<8;++i)if(near(local,handles[i],radius)){s->mode=9+i;hit=true;break;}
            if(!hit){if(s->group)hit=s->bounds.contains(local);else for(const auto& quad:s->quads)hit|=quad.containsPoint(local,Qt::OddEvenFill);if(!hit)return;}
        }
    }
    light_move_session_=std::move(s);update();
}
void Canvas::move_light_move(QPointF raw,Qt::KeyboardModifiers modifiers){
    auto s=light_move_session_;if(!s)return;
    if(document!=s->owner||light_table_model!=s->model||s->model->revision()!=s->revision||document->state_generation()!=s->generation||size()!=s->size||document_to_viewport()!=s->viewport){light_move_session_.reset();update();return;}
    const auto point=document_point(raw);if(point==s->previous)return;
    if(!std::isfinite(point.x())||!std::isfinite(point.y())||std::abs(point.x())>1000000||std::abs(point.y())>1000000){light_move_session_.reset();update();return;}
    s->previous=point;s->moved=true;s->delta=QTransform();
    if(s->mode==4||s->mode==17){auto delta=point-s->start;if(modifiers&Qt::ShiftModifier){const auto length=std::hypot(delta.x(),delta.y());const auto angle=std::round(std::atan2(delta.y(),delta.x())/(std::numbers::pi/4))*(std::numbers::pi/4);delta={length*std::cos(angle),length*std::sin(angle)};}s->delta.translate(s->group?-delta.x():delta.x(),s->group?-delta.y():delta.y());}
    else if(s->mode<=8){
        const auto denominator=s->start.x()-s->center.x();if(denominator==0){light_move_session_.reset();update();return;}
        auto ratio=(point.x()-s->center.x())/denominator;if(!std::isfinite(ratio)||ratio<=0){light_move_session_.reset();update();return;}
        // Native group mode scales the viewport and applies the inverse to rows.
        if(s->group)ratio=std::clamp(s->zoom*ratio,0.1,10.0)/s->zoom;
        s->ratio=s->group?1/ratio:ratio;
        s->delta.translate(s->center.x(),s->center.y());s->delta.scale(s->ratio,s->ratio);s->delta.translate(-s->center.x(),-s->center.y());
    }else {
        const auto angle=[&](QPointF p){return int(std::atan2(p.y()-s->center.y(),p.x()-s->center.x())*180/std::numbers::pi);};
        s->angle=angle(point)-angle(s->start);if(modifiers&Qt::ShiftModifier)s->angle-=s->angle%45;
        s->delta.translate(s->center.x(),s->center.y());s->delta.rotate(s->group?-s->angle:s->angle);s->delta.translate(-s->center.x(),-s->center.y());
    }
    update();
}
void Canvas::finish_light_move(){
    auto s=std::exchange(light_move_session_,{});if(!s)return;
    if(!s->moved||document!=s->owner||light_table_model!=s->model||s->model->revision()!=s->revision||document->state_generation()!=s->generation||size()!=s->size||document_to_viewport()!=s->viewport){update();return;}
    const auto page_center=LightTableGeometry::from_document(document->data,bool(document->data.original)).continuous_center_at(document->data.base.dpi);
    auto prepared=s->transforms;
    for(auto& [id,t]:prepared){const auto center=page_center+t.offset;if(s->mode!=17)t.offset=s->delta.map(center)-page_center;
        if(s->mode>=5&&s->mode<=8)t.scale_percent=int(std::clamp(t.scale_percent*s->ratio,5.0,1600.0));
        if(s->mode>=9&&s->mode<=16)t.angle_degrees+=(t.mirror_horizontal!=t.mirror_vertical?-1:1)*(s->group?-s->angle:s->angle);
    }
    std::optional<QPointF> alignment;
    if(s->mode==17||(!s->group&&s->mode==4))alignment=s->set_center+s->delta.map(QPointF());
    // Model preparation may allocate. Publish its no-callback mutation first,
    // then install the view before emitting the single owner notification.
    if(!s->model->apply_tool_transforms(s->revision,prepared,alignment,false,document->data.base.dpi)){update();return;}

    if(s->group&&s->mode!=17){
        if(s->mode==4){const auto delta=-s->delta.map(QPointF());pan_=s->pan+(s->viewport.map(delta)-s->viewport.map(QPointF()));}
        else if(s->mode<=8){zoom_=s->zoom/s->ratio;pan_=s->pan+(s->viewport.map(s->center)-document_to_viewport().map(s->center));}
        else {selection_view_degrees_=(selection_view_degrees_+s->angle)%360;pan_=s->pan+(s->viewport.map(s->center)-document_to_viewport().map(s->center));}
    }
    const QPointer<Canvas> alive(this);s->model->publish_alignment();if(alive)update();
}
void Canvas::nudge_light_move(int x,int y){
    if(!document_handoff_ready()||!light_table_model)return;
    const auto model=light_table_model;const auto* set=model->current_set();if(!set)return;
    std::vector<std::pair<std::uint64_t,LightTableTransform>> changes;
    const bool group=model->selected_entries().empty();const QPointF step=QPointF(x,y)*(0.1*document->data.base.dpi/2.54);const auto delta=group?-step:step;
    for(const auto& item:set->entries)if(group||item->selected){auto t=item->transform.at_dpi(document->data.base.dpi);t.offset+=delta;changes.emplace_back(item->id,t);}
    const auto alignment=group?std::optional<QPointF>{}:std::optional<QPointF>{set->center_at(document->data.base.dpi)+delta};
    if(!model->apply_tool_transforms(model->revision(),changes,alignment,false,document->data.base.dpi))return;
    if(group)pan_+=QPointF(std::round(step.x()*zoom_),std::round(step.y()*zoom_));
    const QPointer<Canvas> alive(this);model->publish_alignment();if(alive)update();
}
void Canvas::paint_light_move(QPainter& painter){
    if(tool!="LTMV"||!light_table_model||!document)return;
    const auto model=light_table_model;const auto* set=model->current_set();if(!set)return;
    const bool group=model->selected_entries().empty();QRectF bounds;std::vector<QPolygonF> quads;
    if(light_move_session_){for(auto q:light_move_session_->quads){if(light_move_session_->mode!=17)q=light_move_session_->delta.map(q);bounds=bounds.isNull()?q.boundingRect():bounds.united(q.boundingRect());quads.push_back(q);}}
    else for(const auto& [id,q]:model->alignment_quads(LightTableGeometry::from_document(document->data,bool(document->data.original))))if(const auto* entry=model->entry(id);entry&&(group||entry->selected)){
        bounds=bounds.isNull()?q.boundingRect():bounds.united(q.boundingRect());quads.push_back(q);
    }
    if(quads.empty())return;
    painter.save();painter.setWorldTransform(document_to_viewport());QPen pen(QColor(50,130,245),1,Qt::DashLine);pen.setCosmetic(true);painter.setPen(pen);painter.setBrush(Qt::NoBrush);
    for(const auto& q:quads)painter.drawPolygon(q);painter.drawRect(bounds);
    const double r=4/std::max(zoom_,0.01);painter.setBrush(Qt::white);for(const auto& p:corners(bounds))painter.drawRect(QRectF(p-QPointF(r,r),QSizeF(r*2,r*2)));
    const auto ring=bounds.adjusted(-r*3.5,-r*3.5,r*3.5,r*3.5);
    for(const auto p:std::vector<QPointF>{ring.topLeft(),{ring.center().x(),ring.top()},ring.topRight(),{ring.right(),ring.center().y()},ring.bottomRight(),{ring.center().x(),ring.bottom()},ring.bottomLeft(),{ring.left(),ring.center().y()}})painter.drawEllipse(p,r,r);
    auto alignment=LightTableGeometry::from_document(document->data,bool(document->data.original)).continuous_center_at(document->data.base.dpi)+set->center_at(document->data.base.dpi);
    if(light_move_session_&&light_move_session_->mode==17)alignment=light_move_session_->delta.map(alignment);
    painter.drawEllipse(alignment,r,r);
    if(light_move_show_guideline){painter.drawLine(QPointF(alignment.x(),0),QPointF(alignment.x(),document->data.base.height()));painter.drawLine(QPointF(0,alignment.y()),QPointF(document->data.base.width(),alignment.y()));}
    painter.restore();
}
}
