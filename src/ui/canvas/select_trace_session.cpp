#include "canvas.hpp"
#include "edit_target_snapshot.hpp"
#include "retas/selection_trace_stroke.hpp"
#include "retas/raster_stroke_geometry.hpp"
#include <QPainter>
#include <QPointer>
#include <cmath>
#include <stdexcept>

namespace paintman {
struct Canvas::TraceViewSession {
    std::shared_ptr<retas::Document> owner;
    std::uint64_t generation{},selection_generation{},floating_generation{};
    retas::RegionSelection selection;
    std::shared_ptr<const retas::FloatingSelection> floating;
    retas::SelectTraceSettings settings;
    retas::SelectionCombine combine{};
    EditTargetSnapshot target;
    QTransform viewport;
    QSize viewport_size;
    int page_width{},page_height{};
    double dpi{};
    std::unique_ptr<retas::TraceStrokeSession> stroke;
    explicit TraceViewSession(const std::shared_ptr<retas::Document>& doc):owner(doc),target(*doc){}
};
std::shared_ptr<retas::Document> Canvas::trace_gesture_document() const {return trace_session_?trace_session_->owner:nullptr;}
bool Canvas::trace_target_matches() const {
    const auto& s=trace_session_;
    return s&&document==s->owner&&tool=="SLTR"&&drawing_&&document->state_generation()==s->generation
        &&document->region_selection_generation()==s->selection_generation&&document->region_selection==s->selection
        &&document->floating_selection_generation()==s->floating_generation&&document->floating_selection()==s->floating
        &&s->target.matches(*document)&&document->data.base.width()==s->page_width&&document->data.base.height()==s->page_height
        &&document->data.base.dpi==s->dpi&&document_to_viewport()==s->viewport&&size()==s->viewport_size;
}
retas::Point Canvas::trace_point(QPointF raw) const {
    const auto& s=*trace_session_;const auto local=s.viewport.inverted().map(raw)-QPointF(s.selection.origin[0],s.selection.origin[1]);
    return {retas::raster_stroke_detail::temp_grid_coordinate(local.x()),retas::raster_stroke_detail::temp_grid_coordinate(local.y())};
}
void Canvas::begin_trace(QPointF raw,qreal pressure,Qt::KeyboardModifiers modifiers){
    if(!document||tool!="SLTR"||drawing_)return;
    const QPointer<Canvas> alive(this);
    if(wand_nudge_session_)finish_wand_nudge();
    if(!alive||!document||tool!="SLTR")return;
    begin_lasso(raw,modifiers); // Shared hit/move branch only; never create a lasso for SLTR.
    if(!alive||!document||tool!="SLTR"||drawing_||lasso_session_)return;
    auto s=std::make_shared<TraceViewSession>(document);
    s->generation=document->state_generation();s->selection_generation=document->region_selection_generation();
    s->selection=document->region_selection;s->floating=document->floating_selection();s->floating_generation=document->floating_selection_generation();
    s->settings=select_trace_settings;s->viewport=document_to_viewport();s->viewport_size=size();
    s->page_width=document->data.base.width();s->page_height=document->data.base.height();s->dpi=document->data.base.dpi;
    int mode=s->settings.create_type;
    if(s->selection.active()){
        if(modifiers&Qt::ShiftModifier)mode=modifiers&Qt::AltModifier?3:1;
        else if(modifiers&Qt::AltModifier)mode=2;
    }
    if(mode<0||mode>3||s->settings.validation_mode<0||s->settings.validation_mode>3)
        throw std::invalid_argument("描画选择组合或选择类型无效。");
    s->combine=static_cast<retas::SelectionCombine>(mode);
    const auto carrier=retas::selection_carrier_size(s->selection,s->page_width,s->page_height);
    const auto runtime=retas::configure_trace_stroke(s->settings,s->dpi,fill_settings.use_mm_for_tools!=0,int(std::round(zoom()*4096)));
    s->stroke=std::make_unique<retas::TraceStrokeSession>(carrier[0],carrier[1],runtime);
    const auto local=s->viewport.inverted().map(raw)-QPointF(s->selection.origin[0],s->selection.origin[1]);
    const retas::Point point{retas::raster_stroke_detail::temp_grid_coordinate(local.x()),retas::raster_stroke_detail::temp_grid_coordinate(local.y())};
    const auto result=s->stroke->begin(point,pressure);
    if(!result.handled)throw std::runtime_error(result.error);
    if(result.cancelled)return;
    trace_session_=std::move(s);drawing_=true;++fill_session_serial_;
    grabMouse();if(alive)update();
}
void Canvas::move_trace(QPointF raw,qreal pressure){
    if(!trace_target_matches())throw std::runtime_error("描画选择期间画稿、选区或视图已改变。");
    const auto result=trace_session_->stroke->append(trace_point(raw),pressure);
    if(!result.handled)throw std::runtime_error(result.error);
    if(result.cancelled){cancel_trace();return;}
    update();
}
void Canvas::finish_trace(QPointF raw,qreal pressure){
    if(!trace_target_matches())throw std::runtime_error("描画选择期间画稿、选区或视图已改变。");
    const auto s=trace_session_;const auto owner=s->owner;
    const auto result=s->stroke->finish(trace_point(raw),pressure);
    if(!result.handled)throw std::runtime_error(result.error);
    if(result.cancelled){cancel_trace();return;}
    // Native success includes a geometrically empty trace. Validator/combine
    // decide the selection result; a zero newly-set-bit count is not a veto.
    const auto bounds=s->stroke->commit_bounds();const bool materializing=owner->has_floating_selection();
    owner->edit_region_selection("描画选择",[&](const retas::DocumentData& data,const retas::RegionSelection& previous){
        if(!trace_target_matches())throw std::runtime_error("提交描画选择期间目标已改变。");
        retas::SelectionMaskValidator validator;
        if(s->settings.validation_mode)validator=[&](retas::Rect& region,retas::BinaryMask& mask){
            return retas::validate_selection_mask(data,previous,s->settings.validation_mode,region,mask);
        };
        return retas::combine_selection_mask(previous,s->combine,s->page_width,s->page_height,bounds,s->stroke->mask(),validator);
    });
    const QPointer<Canvas> alive(this);const auto notify=changed;const auto report=error;
    trace_session_.reset();drawing_=false;const auto serial=++fill_session_serial_;
    if(QWidget::mouseGrabber()==this)releaseMouse();
    Canvas::redraw_selection_views(owner);
    if(materializing){
        try{Canvas::refresh_content_views(owner);}catch(const std::exception& e){if(alive&&report)try{report(QString::fromUtf8(e.what()));}catch(...){}}
        return;
    }
    if(alive&&serial==fill_session_serial_&&document==owner&&document_handoff_ready()&&notify)
        try{notify();}catch(const std::exception& e){if(alive&&report)try{report(QString::fromUtf8(e.what()));}catch(...){}}
}
void Canvas::cancel_trace(){
    if(!trace_session_)return;
    trace_session_.reset();drawing_=false;tablet_active_=false;++fill_session_serial_;
    const QPointer<Canvas> alive(this);
    if(QWidget::mouseGrabber()==this)releaseMouse();
    if(alive)update();
}
void Canvas::paint_trace_preview(QPainter& painter){
    if(!trace_session_)return;
    const auto& s=*trace_session_;const auto area=drawable_rect();if(area.isEmpty())return;
    // View-resolution coverage avoids a full RGBA allocation for the one-bit
    // carrier. This view-local preview never writes document selection/pixels.
    const int step=std::max(1,int(std::ceil(std::sqrt(double(area.width())*area.height()/(4.0*1024*1024)))));
    QImage image((area.width()+step-1)/step,(area.height()+step-1)/step,QImage::Format_ARGB32_Premultiplied);
    if(image.isNull())return;image.fill(Qt::transparent);
    const auto inverse=s.viewport.inverted();const auto& mask=s.stroke->mask();
    for(int y=0;y<image.height();++y){auto* row=reinterpret_cast<QRgb*>(image.scanLine(y));for(int x=0;x<image.width();++x){
        const auto local=inverse.map(QPointF(area.x()+(x+.5)*step,area.y()+(y+.5)*step))-QPointF(s.selection.origin[0],s.selection.origin[1]);
        if(local.x()>=0&&local.y()>=0&&local.x()<mask.width()&&local.y()<mask.height()&&mask.test(int(local.x()),int(local.y())))
            row[x]=qRgba(255,255,255,255);
    }}
    painter.save();painter.resetTransform();painter.setClipRect(area);
    painter.setCompositionMode(QPainter::RasterOp_SourceXorDestination);painter.drawImage(area,image);painter.restore();
}
}
