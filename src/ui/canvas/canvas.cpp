#include "retas/capacity.hpp"
#include "retas/raster_stroke_session.hpp"
#include "canvas.hpp"
#include "retas/stylos_pen.hpp"
#include "../options/stylos_pen_options.hpp"
#include "retas/numeric.hpp"
#include "edit_target_snapshot.hpp"
#include "tool_pointer_geometry.hpp"
#include "retas/mask_geometry.hpp"
#include "../../vector/geometry/vector_temporary_coordinates.hpp"
#include "../../tools/vector/stylos_filter_range.hpp"
#include "retas/filter_tools.hpp"
#include "../panels/light_table.hpp"
#include "../io/text_render.hpp"
#include "retas/numeric.hpp"
#include "retas/raster_stroke_pixels.hpp"
#include "retas/ruler.hpp"
#include <QCoreApplication>
#include <QAbstractEventDispatcher>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPointer>
#include "../preference_settings.hpp"
#include <QTabletEvent>
#include <QTimer>
#include <QWheelEvent>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <exception>
#include <limits>
#include <numbers>

namespace paintman {
namespace {
bool contour_edit_key(int key){return key==Qt::Key_Escape||key==Qt::Key_Return||key==Qt::Key_Enter;}

#ifdef Q_OS_MACOS
constexpr auto stylos_platform=retas::StylosInputPlatform::MacI386;
#else
constexpr auto stylos_platform=retas::StylosInputPlatform::Win32;
#endif
// UI-thread-only inventory: a delayed whole-document baseline must not overlap
// a new edit from another view of that document.
std::vector<QPointer<Canvas>> canvas_views;
bool contains_client(QRect area,QPointF point){
    return point.x()>=area.x()&&point.x()<area.x()+area.width()&&point.y()>=area.y()&&point.y()<area.y()+area.height();
}
void redraw_overlays(const std::shared_ptr<retas::Document>& owner) noexcept{
    const auto count=canvas_views.size();
    for(std::size_t index=0;index<count&&index<canvas_views.size();++index){
        const QPointer<Canvas> view=canvas_views[index];
        if(view&&view->document==owner)try{view->update();}catch(...){}
    }
}

std::optional<QPoint> layer_origin(const retas::Layer& layer,int width,int height){
    const auto x=std::int64_t(layer.common.x),y=std::int64_t(layer.common.y);
    if(x+width>INT32_MAX||y+height>INT32_MAX)return {};
    return QPoint(int(x),int(y));
}
std::optional<QPoint> fill_origin(const retas::Layer& layer,const retas::Plane& plane){
    if(!plane.raster&&(plane.family&0xf0000000u)!=0x20000000u)return {};
    return layer_origin(layer,plane.raster?plane.raster->width:layer.common.width,
        plane.raster?plane.raster->height:layer.common.height);
}

std::optional<retas::RasterSelection> owner_selection(retas::RegionSelection selection,std::array<int,2> origin,int width,int height){
    if(selection.state==retas::SelectionLayerState::Rectangle){
        if(!selection.mask){
            const auto carrier=retas::selection_carrier_size(selection,width,height);auto mask=std::make_shared<retas::BinaryMask>(carrier[0],carrier[1]);
            const auto& b=selection.bounds;const int left=int(std::clamp<std::int64_t>(b.x,0,carrier[0])),top=int(std::clamp<std::int64_t>(b.y,0,carrier[1]));
            const auto right=std::clamp<std::int64_t>(std::int64_t(b.x)+std::max(0,b.width),left,carrier[0]),bottom=std::clamp<std::int64_t>(std::int64_t(b.y)+std::max(0,b.height),top,carrier[1]);
            for(int y=top;y<bottom;++y)for(int x=left;x<right;++x)mask->set(x,y);selection.mask=std::move(mask);
        }selection.state=retas::SelectionLayerState::Mask;
    }
    return retas::project_selection(selection,origin,width,height);
}

QRect polygon_mask(retas::BinaryMask& mask,const std::vector<QPoint>& points,
                   std::int64_t max_rows=std::numeric_limits<std::int64_t>::max()){
    std::vector<retas::MaskPoint> vertices;vertices.reserve(points.size());
    for(const auto p:points)vertices.push_back({p.x(),p.y()});
    const auto bounds=retas::mask_polygon(mask,vertices,max_rows);
    return {bounds.x,bounds.y,bounds.width,bounds.height};
}

QRectF screen_range_rectangle(QPointF anchor,QPointF tip){
    auto box=QRectF(anchor,tip).normalized();
    if(box.width()==0)box.setWidth(1);
    if(box.height()==0)box.setHeight(1);
    return box;
}

int undo_delay_ms(double seconds){
    const double milliseconds=seconds*1000.0;
    if(!std::isfinite(milliseconds)||milliseconds<0||milliseconds>std::numeric_limits<int>::max())
        throw std::invalid_argument("撤销合并时间无效。");
    return static_cast<int>(milliseconds);
}

constexpr double minimum_zoom=0.1;
constexpr double maximum_zoom=10.0;
constexpr double minimum_point_zoom=0.1;
constexpr double maximum_point_zoom=10.0;
constexpr std::array<double,19> native_zoom_scales{
    0.0625,0.0833,0.1,0.125,0.167,0.25,0.5,1.0,2.0,3.0,4.0,5.0,6.0,7.0,8.0,9.0,10.0,12.0,16.0
};

double normalized_zoom(double value){
    if(!std::isfinite(value))throw std::invalid_argument("缩放倍率无效。");
    const auto clamped=std::clamp(value,minimum_zoom,maximum_zoom);
    const auto units=retas::legacy_rt_double_to_int(clamped*4096.0);
    if(!units)throw std::invalid_argument("缩放倍率超出支持范围。");
    return *units/4096.0;
}

int zoom_units(double value){return static_cast<int>(normalized_zoom(value)*4096.0);}

QPointF discrete_view_point(QPointF point){
    return {qreal(static_cast<int>(point.x())),qreal(static_cast<int>(point.y()))};
}

double stepped_zoom(double current,bool zoom_in){
    const auto current_units=zoom_units(current);
    if(zoom_in){
        if(current_units>=zoom_units(maximum_point_zoom))return current;
        for(const auto candidate:native_zoom_scales)
            if(zoom_units(candidate)>current_units&&candidate<=maximum_point_zoom)return candidate;
        return current;
    }
    if(current_units<=zoom_units(minimum_point_zoom))return current;
    for(auto candidate=native_zoom_scales.rbegin();candidate!=native_zoom_scales.rend();++candidate)
        if(zoom_units(*candidate)<current_units&&*candidate>=minimum_point_zoom)return *candidate;
    return current;
}

bool is_line_plane(std::uint32_t family){
    switch(family){
        case 0x11110001:
        case 0x11110002:
        case 0x11410001:
        case 0x11210001:
        case 0x11220001:
        case 0x11240001:return true;
        default:return false;
    }
}



void report_if_alive(const QPointer<Canvas>& alive,const std::function<void(QString)>& report,QString message){
    if(!alive||!report)return;
    try{report(std::move(message));}catch(...){}
}

double normalized_pressure(qreal pressure){
    const auto sample=std::isfinite(pressure)?std::clamp(double(pressure),0.0,1.0):0.0;
    return int(sample*255.0)/255.0;
}

// Static analysis closes the gesture shapes, width/pressure inputs, and SPFL
// anchor/work bounds. The native scratch pen's edge-coverage rule is still an
// explicit residual, so this deterministic pixel-centre rasterizer must not be
// used as evidence of pixel parity until it is compared with original output.
QRect mask_segment(retas::BinaryMask& mask,QPointF from,QPointF to,double from_width,double to_width,
                   std::uint64_t max_scan=std::numeric_limits<std::uint64_t>::max()){
    if(mask.width()<=0||mask.height()<=0||!std::isfinite(from.x())||!std::isfinite(from.y())
        ||!std::isfinite(to.x())||!std::isfinite(to.y())||!std::isfinite(from_width)
        ||!std::isfinite(to_width)||from_width<0||to_width<0||(from_width==0&&to_width==0))return {};
    const auto maximum_radius=std::max(from_width,to_width)/2.0;
    const auto minimum_x=std::min(from.x(),to.x())-maximum_radius;
    const auto maximum_x=std::max(from.x(),to.x())+maximum_radius;
    const auto minimum_y=std::min(from.y(),to.y())-maximum_radius;
    const auto maximum_y=std::max(from.y(),to.y())+maximum_radius;
    const auto lower=[&](double value,int limit){
        if(value<=0)return 0;
        if(value>=limit)return limit;
        return static_cast<int>(std::floor(value));
    };
    const auto upper=[&](double value,int limit){
        if(value<0)return -1;
        if(value>=limit-1)return limit-1;
        return static_cast<int>(std::ceil(value));
    };
    const int left=lower(minimum_x,mask.width());
    const int right=upper(maximum_x,mask.width());
    const int top=lower(minimum_y,mask.height());
    const int bottom=upper(maximum_y,mask.height());
    if(left>right||top>bottom)return {};
    if(std::uint64_t(right-left+1)*std::uint64_t(bottom-top+1)>max_scan)
        throw std::invalid_argument("作用范围过大，请分段操作或缩小范围。");
    const auto delta=to-from;
    const auto length_squared=delta.x()*delta.x()+delta.y()*delta.y();
    if(!std::isfinite(length_squared))return {};
    QRect dirty;
    for(int y=top;y<=bottom;++y)for(int x=left;x<=right;++x){
        double t{};
        if(length_squared>0)t=std::clamp(((x-from.x())*delta.x()+(y-from.y())*delta.y())/length_squared,0.0,1.0);
        const auto center=from+delta*t;
        const auto radius=(from_width+(to_width-from_width)*t)/2.0;
        if(radius<=0)continue;
        const auto dx=x-center.x(),dy=y-center.y();
        if(dx*dx+dy*dy>radius*radius)continue;
        mask.set(x,y);
        const QRect pixel(x,y,1,1);dirty=dirty.isValid()?dirty.united(pixel):pixel;
    }
    return dirty;
}

retas::Rect fill_rect(QRect rect){return {rect.x(),rect.y(),rect.width(),rect.height()};}
}

QImage display_image(const retas::Raster& raster){
    QImage image(raster.width,raster.height,QImage::Format_ARGB32);image.fill(Qt::transparent);
    for(const auto& [pos,bytes]:raster.tiles){
        const int x0=pos.x*256,y0=pos.y*256;
        for(int y=y0;y<std::min(raster.height,y0+256);++y){
            auto row=reinterpret_cast<QRgb*>(image.scanLine(y));
            if(raster.depth==32&&raster.color_order==3){
                std::memcpy(row+x0,bytes->data()+std::size_t(y-y0)*256*4,std::size_t(std::min(256,raster.width-x0))*4);
            }else for(int x=x0;x<std::min(raster.width,x0+256);++x){
                auto p=raster.pixel(x,y);row[x]=qRgba(p.r/257,p.g/257,p.b/257,p.a/257);
            }
        }
    }
    return image;
}
retas::Raster import_image(const QImage& source,double dpi){
    auto image=source.convertToFormat(QImage::Format_ARGB32);
    retas::Raster result(image.width(),image.height(),32,dpi);
    for(int y=0;y<image.height();++y){
        auto row=reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for(int x=0;x<image.width();++x)if(qAlpha(row[x]))
            result.set_pixel(x,y,retas::Pixel::rgba8(qRed(row[x]),qGreen(row[x]),qBlue(row[x]),qAlpha(row[x])));
    }
    return result;
}
Canvas::Canvas(std::shared_ptr<retas::Document> doc,QWidget* parent):QWidget(parent),document(std::move(doc)){
    retas::ensure_attached_temporary_layers(*document,tool=="PNCL"?8:1);
    guide_color_=guide_color();
    setFocusPolicy(Qt::StrongFocus);setMouseTracking(true);setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_TabletTracking);
    const auto poll_pointer=[this]{
        const QPointer<Canvas> alive(this);const auto report=error;
        try{poll_stylos_pointer();}catch(const std::exception& e){
            if(alive){cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        }
    };
    pen_undo_timer_=new QTimer(this);pen_undo_timer_->setSingleShot(true);
    pen_undo_timer_->setTimerType(Qt::PreciseTimer);
    connect(pen_undo_timer_,&QTimer::timeout,this,[this]{pen_history_.reset();});
    stylos_mouse_poll_=new QTimer(this);
    stylos_mouse_poll_->setSingleShot(true);
    connect(stylos_mouse_poll_,&QTimer::timeout,this,[this,poll_pointer]{
        if(!tablet_active_)poll_pointer();
    });
#ifdef Q_OS_MACOS
    connect(QAbstractEventDispatcher::instance(thread()),&QAbstractEventDispatcher::aboutToBlock,this,[this,poll_pointer]{
        if(tablet_active_)poll_pointer();
    });
#endif
    QCoreApplication::instance()->installEventFilter(this);
    spread_fill_timer_=new QTimer(this);spread_fill_timer_->setSingleShot(true);
    connect(spread_fill_timer_,&QTimer::timeout,this,[this]{flush_spread_fill();});
    setMinimumSize(200,160);refresh();
    canvas_views.emplace_back(this);
}
Canvas::~Canvas(){
    const auto text_owner=text_gesture_document();
    std::erase_if(canvas_views,[this](const auto& view){return !view||view==this;});
    cancel_extended(false);
    detach_filter_temporary();
    if(stamp_source->lock()==document&&std::none_of(canvas_views.begin(),canvas_views.end(),[this](const auto& view){return view&&view->document==document;}))stamp_tool->clear();
    cancel_text();light_move_session_.reset();
    if(text_owner)try{refresh_content_views(text_owner);}catch(...){}
    if(wand_nudge_session_)finish_wand_nudge();
    // A private brush preview never wrote DocumentData. Restoring its old
    // baseline here would overwrite later runtime-only target changes.
    if(raster_stroke_session_){detach_raster_stroke_temporaries();raster_stroke_session_.reset();before_.reset();drawing_=false;}
    trace_session_.reset();
    end_lasso_move();lasso_session_.reset();
    if(guide_edit_session_&&rollback_guide_edit())redraw_overlays(guide_edit_session_->owner);
    if(guide_create_session_&&rollback_guide_create())redraw_overlays(guide_create_session_->owner);
    if(spread_fill_timer_)spread_fill_timer_->stop();
    const auto owner=before_?before_->owner:document;
    if(spread_fill_pending_&&spread_fill_changed_&&baseline_current()){
        try{owner->commit(before_->data,"延伸填充",retas::HistorySelection::PreserveCurrent);before_.reset();}
        catch(...){owner->data=std::move(before_->data);before_.reset();}
    }else if(before_){
        if(layer_move_session_&&layer_move_session_->guide_before){
            if(guide_move_owned()){rollback_guide_move();redraw_overlays(owner);}
        }else if(baseline_current()){
            if(layer_move_session_&&layer_move_session_->grid_before){
                owner->grid.origin=layer_move_session_->grid_before->origin;owner->grid.position=layer_move_session_->grid_before->position;
                redraw_overlays(owner);
            }else{
                owner->data=std::move(before_->data);
                if(layer_move_session_&&layer_move_session_->attached_before&&owner->attached_temporary_generation()==layer_move_session_->attached_generation)
                    owner->publish_attached_temporary_layers(*layer_move_session_->attached_before);
            }
        }
        before_.reset();
    }
    if(QCoreApplication::instance())QCoreApplication::instance()->removeEventFilter(this);
}
void Canvas::set_grid_visible(bool visible){
    if(!document)return;
    const auto owner=document;const bool enable=visible&&!owner->grid.enabled;
    const auto peers=enable?canvas_views:std::vector<QPointer<Canvas>>{};
    const QPointer<Canvas> alive(this);
    // Publish before rollback callbacks; a nested visibility change wins.
    const auto visibility_revision=++grid_visibility_revision_;grid_visible=visible;if(visible)owner->grid.enabled=true;
    update();
    for(const auto& peer:peers)if(peer&&peer!=this&&peer->document==owner)peer->update();
    if(!alive||document!=owner||grid_visibility_revision_!=visibility_revision)return;
    if(!visible&&layer_move_session_&&layer_move_session_->target==retas::LayerMoveTarget::Grid)cancel_gesture();
}
void Canvas::set_guide_visible(bool visible){
    if(!document)return;
    const auto owner=document;const bool enable=visible&&!owner->guide.enabled;
    const auto peers=enable?canvas_views:std::vector<QPointer<Canvas>>{};
    const QPointer<Canvas> alive(this);
    const auto revision=++guide_visibility_revision_;guide_visible=visible;if(visible)owner->guide.enabled=true;
    update();
    for(const auto& peer:peers)if(peer&&peer!=this&&peer->document==owner)peer->update();
    if(!alive||document!=owner||guide_visibility_revision_!=revision)return;
    if(!visible&&(guide_create_session_||(layer_move_session_&&layer_move_session_->target==retas::LayerMoveTarget::Guide)))cancel_gesture();
}
void Canvas::redraw_guide_views(const std::shared_ptr<retas::Document>& owner) noexcept{redraw_overlays(owner);}
std::uint64_t Canvas::guide_color(){
    bool valid=false;const auto value=PreferenceSettings().value("PrefInfo/GuideColor",qulonglong(0xffffc8c864640000ull)).toULongLong(&valid);
    return valid?value:0xffffc8c864640000ull;
}
void Canvas::set_guide_color(std::uint64_t color){
    PreferenceSettings().setValue("PrefInfo/GuideColor",qulonglong(color));
    const auto count=canvas_views.size();
    for(std::size_t index=0;index<count&&index<canvas_views.size();++index){
        const QPointer<Canvas> view=canvas_views[index];if(view){view->guide_color_=color;view->update();}
    }
}
QRect Canvas::drawable_rect() const {
    const int left=measure_visible_?std::min(22,width()):0,top=measure_visible_?std::min(22,height()):0;
    return {left,top,width()-left,height()-top};
}
QPointF Canvas::drawable_center() const {
    const auto area=drawable_rect();return {qreal(area.x()+area.width()/2),qreal(area.y()+area.height()/2)};
}
QPointF Canvas::viewport_origin(double zoom) const {
    const auto area=drawable_rect();retas::NativeViewport native({document->data.base.width(),document->data.base.height()},{area.width(),area.height()},int(zoom*4096),native_view_orientation());
    return {qreal(area.x()+native.origin().x),qreal(area.y()+native.origin().y)};
}
retas::NativeViewOrientation Canvas::native_view_orientation() const {
    return {selection_view_degrees_,selection_view_mirror_x_,selection_view_mirror_y_,PreferenceSettings().value("PrefInfo/ScrollOutOfImage",0).toInt()!=0};
}
std::optional<retas::NativeViewport> Canvas::native_viewport_projection() const {
    const auto t=document_to_viewport();const auto area=drawable_rect();
    if(!(zoom_>0)||zoom_*4096>INT32_MAX||std::trunc(zoom_*4096)!=zoom_*4096)return {};
    retas::NativeViewport native({document->data.base.width(),document->data.base.height()},{area.width(),area.height()},int(zoom_*4096),native_view_orientation());
    const auto& m=native.forward_matrix();
    if(t.m11()!=double(m.xx)*zoom_/4096||t.m12()!=double(m.yx)*zoom_/4096||t.m21()!=double(m.xy)*zoom_/4096||t.m22()!=double(m.yy)*zoom_/4096||t.m13()!=0||t.m23()!=0||t.m33()!=1)return {};
    const auto sx=native.horizontal().center+area.x()+double(m.tx)/4096-t.dx(),sy=native.vertical().center+area.y()+double(m.ty)/4096-t.dy();
    if(!std::isfinite(sx)||!std::isfinite(sy)||std::trunc(sx)!=sx||std::trunc(sy)!=sy||sx<0||sx>native.horizontal().max_scroll||sy<0||sy>native.vertical().max_scroll)return {};
    native.scroll_to({int(sx),int(sy)});return native;
}
std::optional<retas::NativeViewport> Canvas::clamped_native_viewport_projection() const {
    const auto area=drawable_rect();const auto t=document_to_viewport();
    retas::NativeViewport native({document->data.base.width(),document->data.base.height()},{area.width(),area.height()},int(zoom_*4096),native_view_orientation());
    const auto& m=native.forward_matrix();
    native.scroll_to(retas::truncate_view_point(native.horizontal().center+area.x()+double(m.tx)/4096-t.dx(),native.vertical().center+area.y()+double(m.ty)/4096-t.dy()));return native;
}
void Canvas::set_measure_visible(bool visible){
    if(measure_visible_==visible)return;
    const QPointer<Canvas> alive(this);const auto owner=document;
    auto native=native_viewport_projection();
    const auto revision=++measure_visibility_revision_;measure_visible_=visible;
    if(native){
        const auto area=drawable_rect();native->resize({area.width(),area.height()});
        pan_=QPointF(native->origin().x+area.x(),native->origin().y+area.y())-viewport_origin(zoom_);
    }
    // Fractional Canvas projections retain their continuous center policy.
    cancel_gesture();
    if(!alive||document!=owner||measure_visibility_revision_!=revision)return;
    update();if(changed)changed();
}
void Canvas::refresh(){
    prepare_text_rasters(document->data);
    const auto notify=changed;const auto owner=document;
    const QRect page(0,0,owner->data.base.width(),owner->data.base.height());
    auto candidate=prepare_preview(owner,page,color_check_);publish_preview(std::move(candidate),true);
    rendered_pixels+=std::uint64_t(page.width())*page.height();
    update();if(notify)notify();
}
void Canvas::refresh_region(QRect region){
    const QRect page(0,0,document->data.base.width(),document->data.base.height());
    bool full=cached_.size()!=page.size()||preview_owner_.lock()!=document;
    region=(full?page:region.intersected(page));if(region.isEmpty())return;
    auto candidate=prepare_preview(document,region,color_check_);
    if(!full&&candidate.scene.has_value()!=preview_scene_.has_value()){full=true;region=page;candidate=prepare_preview(document,page,color_check_);}
    publish_preview(std::move(candidate),full);
    rendered_pixels+=std::uint64_t(region.width())*region.height();
    auto viewport=document_to_viewport().mapRect(QRectF(region)).toAlignedRect().adjusted(-2,-2,2,2).intersected(drawable_rect());
    update(viewport);
}
Canvas::PreparedDocumentView Canvas::prepare_document_view(std::shared_ptr<retas::Document> replacement,QPointF center) const {
    if(!replacement||!std::isfinite(center.x())||!std::isfinite(center.y()))throw std::invalid_argument("交换画稿的视图无效");
    prepare_text_rasters(replacement->data);
    PreparedDocumentView result;result.document=std::move(replacement);result.zoom=zoom_;
    auto preview=prepare_preview(result.document,QRect(0,0,result.document->data.base.width(),result.document->data.base.height()),color_check_);
    result.display=std::move(preview.normal);result.color_check=std::move(preview.check);result.color_check_source=std::move(preview.check_source);
    result.preview_layers=std::move(preview.layers);result.preview_scene=std::move(preview.scene);
    result.floating_preview=std::move(preview.helper);result.floating_key=std::move(preview.key);
    if(result.display.isNull())throw std::bad_alloc();
    const auto area=drawable_rect();
    retas::NativeViewport projection({result.document->data.base.width(),result.document->data.base.height()},{area.width(),area.height()},int(result.zoom*4096),native_view_orientation());
    const auto projected=projection.project_document({center.x(),center.y()});const auto origin=projection.origin();
    result.pan=drawable_center()-QPointF(area.x()+origin.x,area.y()+origin.y)-QPointF(projected.x,projected.y);
    result.pixels=std::uint64_t(result.display.width())*result.display.height();
    retas::ensure_attached_temporary_layers(*result.document,tool=="PNCL"?8:1);
    return result;
}
void Canvas::commit_document_view(PreparedDocumentView&& prepared) noexcept {
    Q_ASSERT(document_handoff_ready());
    if(document!=prepared.document)end_pen_history_group();
    document.swap(prepared.document);cached_.swap(prepared.display);color_check_cached_.swap(prepared.color_check);
    preview_layers_.swap(prepared.preview_layers);color_check_source_cached_.swap(prepared.color_check_source);
    preview_scene_.swap(prepared.preview_scene);floating_preview_.swap(prepared.floating_preview);floating_preview_key_.swap(prepared.floating_key);
    if(preview_scene_)preview_scene_->publish_vector_cache_extents(document->data);
    preview_owner_=document;preview_dpi_=document->data.base.dpi;++preview_serial_;
    // sub_456680 projects retained view flags into the rebound document's
    // shared support, including a false flag (which also affects siblings).
    document->grid.enabled=grid_visible;
    document->guide.enabled=guide_visible;
    pan_=prepared.pan;zoom_=prepared.zoom;initial_fit_=false;rendered_pixels+=prepared.pixels;
    rectangle_selection_preview_.reset();zoom_preview_.reset();gesture_damage_={};light_table_scene_.reset();
}
std::optional<retas::Rect> Canvas::selection() const {
    if(!document||!document->region_selection.active())return {};
    return document->region_selection.document_bounds();
}
void Canvas::redraw_selection_views(const std::shared_ptr<retas::Document>& owner) noexcept {
    for(const auto& view:canvas_views)if(view&&view->document==owner)view->update();
}
void Canvas::refresh_content_views(const std::shared_ptr<retas::Document>& owner){
    const auto views=canvas_views;std::exception_ptr failure;
    for(const auto& view:views)if(view&&view->document==owner)try{view->refresh();}catch(...){if(!failure)failure=std::current_exception();}
    if(failure)std::rethrow_exception(failure);
}
void Canvas::refresh_content_region_views(const std::shared_ptr<retas::Document>& owner,QRect region,Canvas* except){
    const auto views=canvas_views;std::exception_ptr failure;
    for(const auto& view:views)if(view&&view!=except&&view->document==owner)try{view->refresh_region(region);}catch(...){if(!failure)failure=std::current_exception();}
    if(failure)std::rethrow_exception(failure);
}
void Canvas::set_selection(const std::optional<retas::Rect>& selected){
    if(!document)return;
    document->set_region_selection(selected?retas::rectangle_selection(*selected,{},document->region_selection.carrier_size):retas::cleared_selection({},document->region_selection.carrier_size));
    redraw_selection_views(document);
}
void Canvas::initialize_preference_view(){
    const auto area=drawable_rect();double chosen=1;
    if(!PreferenceSettings().value("PrefInfo/DefaultScaleOnCreate",0).toInt()){
        chosen=.0625;for(const double scale:{1.0,.5,.25,.167,.125,.1,.0833,.0625})if(document->data.base.width()*scale<=area.width()&&document->data.base.height()*scale<=area.height()){chosen=scale;break;}
    }
    zoom_=std::round(chosen*4096)/4096;pan_={};initial_fit_=false;update();if(changed)changed();
}
void Canvas::fit(){
    if(!settle_layer_move_view_change())return;
    const auto area=drawable_rect();
    zoom_=normalized_zoom(std::min(std::max(1.0,area.width()-64.0)/document->data.base.width(),std::max(1.0,area.height()-64.0)/document->data.base.height()));
    pan_={};initial_fit_=false;update();if(changed)changed();
}
void Canvas::set_zoom(double value){
    const auto normalized=normalized_zoom(value);
    initial_fit_=false;
    if(normalized==zoom_)return;
    if(!settle_layer_move_view_change())return;
    zoom_=normalized;update();if(changed)changed();
}
void Canvas::set_zoom_at(double value,QPointF document_anchor,QPointF viewport_anchor){
    const auto normalized=normalized_zoom(value);
    const auto origin=viewport_origin(normalized);
    const auto area=drawable_rect();retas::NativeViewport projection({document->data.base.width(),document->data.base.height()},{area.width(),area.height()},int(normalized*4096),native_view_orientation());
    const auto projected=projection.project_document({document_anchor.x(),document_anchor.y()});
    const auto next_pan=viewport_anchor-origin-QPointF(projected.x,projected.y);
    initial_fit_=false;
    if(normalized==zoom_&&next_pan==pan_)return;
    if(!settle_layer_move_view_change())return;
    zoom_=normalized;pan_=next_pan;
    update();if(changed)changed();
}
void Canvas::step_zoom_at(bool zoom_in,QPointF viewport_anchor){
    const auto target=stepped_zoom(zoom_,zoom_in);
    if(target==zoom_)return;
    set_zoom_at(target,document_point(viewport_anchor),viewport_anchor);
}
void Canvas::set_native_zoom_at(double value,QPointF viewport_anchor){
    const auto normalized=normalized_zoom(value);
    if(!settle_layer_move_view_change())return;
    if(auto native=clamped_native_viewport_projection()){
        const auto area=drawable_rect();native->set_zoom(int(normalized*4096),retas::truncate_view_point(viewport_anchor.x()-area.x(),viewport_anchor.y()-area.y()));
        const auto next=QPointF(native->origin().x+area.x(),native->origin().y+area.y())-viewport_origin(normalized);
        initial_fit_=false;if(normalized==zoom_&&next==pan_)return;
        zoom_=normalized;pan_=next;const QPointer<Canvas> alive(this);const auto notify=changed;const auto report=error;update();
        if(notify)try{notify();}catch(const std::exception& e){report_if_alive(alive,report,QString::fromUtf8(e.what()));}return;
    }
    set_zoom_at(normalized,document_point(viewport_anchor),drawable_center());
}
void Canvas::step_native_zoom_at(bool zoom_in,QPointF viewport_anchor){
    const auto target=stepped_zoom(zoom_,zoom_in);if(target!=zoom_)set_native_zoom_at(target,viewport_anchor);
}
void Canvas::step_zoom(bool zoom_in){step_zoom_at(zoom_in,drawable_center());}
QTransform Canvas::document_to_viewport() const {
    const auto origin=viewport_origin(zoom_)+pan_;const auto orientation=native_view_orientation();
    if(orientation.degrees||orientation.mirror_x||orientation.mirror_y||orientation.special_center){
        const auto area=drawable_rect();retas::NativeViewport native({document->data.base.width(),document->data.base.height()},{area.width(),area.height()},int(zoom_*4096),orientation);const auto& m=native.forward_matrix();
        return {double(m.xx)*zoom_/4096,double(m.yx)*zoom_/4096,double(m.xy)*zoom_/4096,double(m.yy)*zoom_/4096,origin.x()+double(m.tx)/4096,origin.y()+double(m.ty)/4096};
    }
    return {zoom_,0,0,zoom_,origin.x(),origin.y()};
}
void Canvas::set_view_transform(double value,QPointF pan){
    const auto normalized=normalized_zoom(value);initial_fit_=false;
    if(normalized==zoom_&&pan==pan_)return;
    if(!settle_layer_move_view_change())return;
    zoom_=normalized;pan_=pan;update();if(changed)changed();
}
void Canvas::set_color_check(bool enabled){
    if(color_check_==enabled)return;
    auto candidate=prepare_preview(document,QRect(0,0,document->data.base.width(),document->data.base.height()),enabled);
    publish_preview(std::move(candidate),true);color_check_=enabled;
    const auto notify=changed;update();if(notify)notify();
}
void Canvas::set_paint_check_rgb(bool enabled){
    if(paint_check_rgb_==enabled)return;
    const auto previous=paint_check_rgb_;paint_check_rgb_=enabled;
    if(color_check_)try{auto candidate=prepare_preview(document,QRect(0,0,document->data.base.width(),document->data.base.height()),true);publish_preview(std::move(candidate),true);}
    catch(...){paint_check_rgb_=previous;throw;}
    const auto notify=changed;update();if(notify)notify();
}
QPointF Canvas::document_point(QPointF p) const {
    if(selection_view_degrees_||selection_view_mirror_x_||selection_view_mirror_y_)if(auto native=native_viewport_projection()){
        const auto area=drawable_rect();const auto result=native->layer_move_mapper().map_continuous({p.x()-area.x(),p.y()-area.y()});return {result.x,result.y};
    }
    return document_to_viewport().inverted().map(p);
}
bool Canvas::route_stylos_contour_key(QKeyEvent* event){
    if(!filter_tool_session_||!filter_tool_session_->stylos_drawing_range||filter_tool_session_->pen_type!=2||
       filter_tool_session_->pointer_down||!contour_edit_key(event->key()))return false;
    if(event->type()==QEvent::ShortcutOverride)event->accept();
    else if(event->type()==QEvent::KeyPress)keyPressEvent(event);
    else return false;
    return true;
}
bool Canvas::event(QEvent* event){
#ifdef Q_OS_MACOS
    if(event->type()==QEvent::KeyPress||event->type()==QEvent::KeyRelease){
        const auto* key=static_cast<QKeyEvent*>(event);
        if(key->key()==Qt::Key_Shift&&key->nativeVirtualKey()==0x38)stylos_left_shift_=event->type()==QEvent::KeyPress;
    }
    if(event->type()==QEvent::KeyPress){
        const auto* key=static_cast<QKeyEvent*>(event);
        if(key->key()==Qt::Key_Alt&&key->nativeVirtualKey()==0x3a){
            stylos_left_option_=true;position_drawing_cursor(drawing_cursor_.position,key->modifiers()|Qt::AltModifier);
        }
    }
#endif
    if((event->type()==QEvent::ShortcutOverride||event->type()==QEvent::KeyPress)&&stylos_modal_drag_active()){
        // Stylos 46A1E0 drains keyboard messages during a held stroke.
        event->accept();return true;
    }
    if(event->type()==QEvent::Leave||event->type()==QEvent::WindowDeactivate)
        position_drawing_cursor({},Qt::NoModifier);
    else if(event->type()==QEvent::Enter){
        refresh_preference_cursor(extended_pointer_down());
        const auto* enter=static_cast<QEnterEvent*>(event);
        position_drawing_cursor(discrete_view_point(enter->position()).toPoint(),enter->modifiers());
    }
    if(event->type()==QEvent::FocusOut||event->type()==QEvent::WindowDeactivate){space_hand_down_=false;stylos_left_option_=false;stylos_left_shift_=false;}
    if(extended_gesture_&&event->type()==QEvent::ShortcutOverride){const auto key=static_cast<QKeyEvent*>(event)->key();if(key==Qt::Key_Escape||key==Qt::Key_Return||key==Qt::Key_Enter){event->accept();return true;}}
    if(extended_gesture_&&(event->type()==QEvent::WindowDeactivate||(event->type()==QEvent::UngrabMouse&&extended_pointer_down()))){const QPointer<Canvas> alive(this);cancel_extended();if(!alive)return true;refresh_preference_cursor();}
    if((event->type()==QEvent::ShortcutOverride||event->type()==QEvent::KeyPress)&&
       route_stylos_contour_key(static_cast<QKeyEvent*>(event)))return true;
    if(event->type()==QEvent::ShortcutOverride&&lasso_pointer_down()){event->accept();return true;}
    if(event->type()==QEvent::ShortcutOverride&&guide_edit_session_){event->accept();return true;}
    if(event->type()==QEvent::ShortcutOverride&&(tool=="LYMV"||tool=="LTMV")){
        auto* key=static_cast<QKeyEvent*>(event);
        if(key->key()>=Qt::Key_Left&&key->key()<=Qt::Key_Down&&!(key->modifiers()&~Qt::ShiftModifier)){
            key->accept();return true;
        }
    }
    if(!text_modal_&&event->type()==QEvent::FocusOut&&(text_session_||light_move_session_||layer_move_session_||guide_create_session_||guide_edit_session_)){
        const QPointer<Canvas> alive(this);cancel_gesture();if(!alive)return true;
    }
    // A released click keeps the polygon point list alive. Qt's normal
    // release of the implicit grab must not cancel that between-click state.
    if(event->type()==QEvent::UngrabMouse&&rect_session_&&rect_session_->rotating)return QWidget::event(event);
    if(event->type()==QEvent::UngrabMouse&&lasso_session_&&!lasso_session_->pointer_down&&QWidget::mouseGrabber()==this)
        return QWidget::event(event);
    if(event->type()==QEvent::UngrabMouse&&filter_tool_session_&&filter_tool_session_->pen_type==2&&!filter_tool_session_->pointer_down&&QWidget::mouseGrabber()==this)
        return QWidget::event(event);
    if((event->type()==QEvent::UngrabMouse||event->type()==QEvent::WindowDeactivate)
        &&!text_modal_&&(text_session_||light_move_session_||drawing_||panning_||zooming_||tablet_active_||spuit_session_)){
        QPointer<Canvas> alive(this);cancel_gesture();if(!alive)return true;
    }
    return QWidget::event(event);
}
bool Canvas::eventFilter(QObject* watched,QEvent* event){
    if(watched==QCoreApplication::instance()&&event->type()==QEvent::TabletLeaveProximity&&tablet_active_){
        cancel_gesture();
        return false;
    }
    return QWidget::eventFilter(watched,event);
}
void Canvas::paintEvent(QPaintEvent* event){
    const QPointer<Canvas> alive(this);const auto owner=document;const auto serial=preview_serial_;
    const auto references=light_table_render_items;const auto report=error;
    std::vector<LightTableRenderItem> items;QImage native_display;QRect native_region;
    std::vector<std::pair<QPoint,QImage>> reference_display;
    try{
        if(!color_check_&&references)items=references();
        if(!alive||document!=owner||preview_serial_!=serial)return;
        if(preview_scene_&&!color_check_){
            native_region=document_to_viewport().inverted().mapRect(QRectF(event->rect())).toAlignedRect().adjusted(-1,-1,1,1).intersected(cached_.rect());
            native_display=compose_native_preview(native_region,items,true);
        }else if(!color_check_&&!items.empty()){
            native_region=document_to_viewport().inverted().mapRect(QRectF(event->rect())).toAlignedRect().adjusted(-1,-1,1,1).intersected(cached_.rect());
            if(!native_region.isEmpty())reference_display=light_table_images(native_region,items);
        }
    }catch(const std::exception& failure){report_if_alive(alive,report,QString::fromUtf8(failure.what()));return;}
    catch(...){report_if_alive(alive,report,QStringLiteral("画布预览未能完成。"));return;}
    QPainter p(this);p.fillRect(rect(),QColor(46,46,46));
    p.save();p.setClipRect(drawable_rect());
    const auto origin=viewport_origin(zoom_)+pan_;
    QRectF canvas=document_to_viewport().mapRect(QRectF(0,0,cached_.width(),cached_.height()));
    p.fillRect(canvas.adjusted(4,4,4,4),QColor(20,22,26));
    p.save();p.setClipRect(canvas,Qt::IntersectClip);p.fillRect(canvas,QColor(255,255,255));
    p.setWorldTransform(document_to_viewport());
    if(preview_scene_&&!color_check_)p.drawImage(native_region.topLeft(),native_display);
    else {for(const auto& [origin,reference]:reference_display)p.drawImage(origin,reference);p.drawImage(QPoint(0,0),view_cache());}
    if(grid_visible&&document->grid.enabled){
        try{
            const auto x_lines=retas::grid_lines(document->grid,0,cached_.width(),zoom_);
            const auto y_lines=retas::grid_lines(document->grid,1,cached_.height(),zoom_);
            for(const int axis:{0,1})for(const auto line:axis?y_lines:x_lines){
                const auto color=PreferenceSettings().value(line.major?"PrefInfo/GridMainColor":"PrefInfo/GridSubColor",qulonglong(line.major?0xffff808080808080ull:0xffffc0c0c0c0c0c0ull)).toULongLong();QPen grid(QColor((color>>8)&255,(color>>24)&255,(color>>40)&255,std::clamp(PreferenceSettings().value("PrefInfo/GridOpacity",50).toInt(),0,100)*255/100));grid.setCosmetic(true);p.setPen(grid);
                if(axis)p.drawLine(0,line.coordinate,cached_.width(),line.coordinate);
                else p.drawLine(line.coordinate,0,line.coordinate,cached_.height());
            }
        }catch(const std::exception&){/* Invalid/out-of-domain overlays do not interrupt drawing the document. */}
    }
    if(guide_visible&&document->guide.enabled){
        // Standard Guide spans the drawable client, including the area
        // outside the artwork. It does not inherit the page/raster clip.
        p.save();p.resetTransform();p.setClipping(false);p.setClipRect(drawable_rect());
        // RTCOLORREF64to32 keeps each channel's high byte. Preserve all low
        // bytes in preferences, and override only the displayed active color.
        const QColor normal((guide_color_>>8)&255,(guide_color_>>24)&255,(guide_color_>>40)&255,(guide_color_>>56)&255);
        for(const auto& record:document->guide.records)try{
            QPen pen(record.marker?QColor(255,0,0):normal);pen.setCosmetic(true);p.setPen(pen);
            const int coordinate=retas::guide_coordinate(document->guide,record);
            const auto transform=document_to_viewport();
            // Native drawing treats every nonzero discriminator as vertical;
            // movement separately uses ==1 for X, preserving legacy raw data.
            const auto area=drawable_rect();
            const auto document_area=transform.inverted().mapRect(QRectF(area)).adjusted(-1,-1,1,1);
            if(record.orientation)p.drawLine(transform.map(QPointF(coordinate,document_area.top())),transform.map(QPointF(coordinate,document_area.bottom())));
            else p.drawLine(transform.map(QPointF(document_area.left(),coordinate)),transform.map(QPointF(document_area.right(),coordinate)));
        }catch(const std::exception&){/* Out-of-domain runtime records do not interrupt artwork drawing. */}
        p.restore();
    }
    if(rectangle_selection_preview_){
        const auto& selected=*rectangle_selection_preview_;QPen pen(Qt::black,1,Qt::DashLine);pen.setCosmetic(true);p.setPen(pen);
        p.drawRect(QRectF(selected.x,selected.y,selected.width,selected.height));
    }else paint_region_selection(p);paint_rect_preview(p);
    paint_trace_preview(p);paint_extended(p);
    if(auto session=document->floating_transform();session&&session->state().origin==reinterpret_cast<std::uintptr_t>(this)){
        const auto packet=session->state().packet;
        p.save();p.setWorldTransform(document_to_viewport());
        QPolygonF outline;for(const auto pt:packet.quad)outline<<QPointF(pt.x,pt.y);
        QPen pen(Qt::black,1,Qt::DashLine);pen.setCosmetic(true);p.setPen(pen);p.setBrush(Qt::NoBrush);p.drawPolygon(outline);
        p.resetTransform();p.setBrush(Qt::white);p.setPen(Qt::black);
        for(int i=0;i<4;++i)for(const auto handle:{outline[i],(outline[i]+outline[(i+1)%4])/2}){
            const auto center=document_to_viewport().map(handle);p.drawRect(QRectF(center-QPointF(3,3),QSizeF(6,6)));}
        p.drawEllipse(document_to_viewport().map(QPointF(packet.pivot.x,packet.pivot.y)),3,3);p.restore();
    }
    if(drawing_&&(tool=="LINE"||tool=="SHAP")){
        QPen pen(QColor(options.color.r/257,options.color.g/257,options.color.b/257));pen.setCosmetic(true);p.setPen(pen);
        if(tool=="LINE")p.drawLine(start_,previous_);else p.drawRect(QRectF(start_,previous_).normalized());
    }
    if(lasso_session_&&!lasso_session_->points.empty()){
        QPolygonF polygon;const auto inverse=lasso_session_->viewport.inverted();
        for(const auto point:lasso_session_->points)polygon<<inverse.map(point);
        polygon<<inverse.map(lasso_session_->tip);
        QPen pen(Qt::black,1,Qt::DashLine);pen.setCosmetic(true);p.setPen(pen);p.setBrush(Qt::NoBrush);p.drawPolygon(polygon);
    }
    if(drawing_&&filter_tool_session_){
        const auto& session=*filter_tool_session_;
        QPen pen(QColor(40,140,235,100));pen.setCapStyle(Qt::RoundCap);pen.setJoinStyle(Qt::RoundJoin);
        if(session.pen_type==1){
            pen.setWidth(1);pen.setCosmetic(true);p.setPen(pen);p.setBrush(QColor(40,140,235,50));
            const auto box=QRectF(session.anchor,session.tip).normalized();
            if(session.rotated_rectangle)p.drawPolygon(session.viewport.inverted().map(QPolygonF(screen_range_rectangle(session.anchor,session.tip))));
            else p.drawRect(box);
            p.setBrush(Qt::NoBrush);
        }
        if(session.pen_type>=2&&!session.points.empty()){
            const auto inverse=session.viewport.inverted();
            QPolygonF polygon;for(const auto& point:session.points)polygon<<inverse.map(point);
            polygon<<inverse.map(session.tip);
            pen.setWidth(1);pen.setCosmetic(true);p.setPen(pen);p.setBrush(Qt::NoBrush);
            if(session.pen_type==3)p.drawPolygon(polygon);else p.drawPolyline(polygon);
        }
        for(const auto& segment:filter_tool_session_->preview){
            const auto width=(segment.from_width+segment.to_width)/2;
            if(width<=0)continue;
            pen.setWidthF(width);p.setPen(pen);
            if(segment.from==segment.to)p.drawEllipse(segment.from,width/2,width/2);
            else p.drawLine(segment.from,segment.to);
        }
    }
    p.restore();
    paint_preference_frames(p);paint_light_move(p);paint_text_handles(p);
    if(zoom_preview_){
        QPen pen(QColor(235,235,235),1,Qt::DashLine);pen.setCosmetic(true);p.setPen(pen);
        p.drawRect(*zoom_preview_);
    }
    p.restore();
    update_drawing_cursor(false);paint_drawing_cursor(p);
    if(measure_visible_)paint_measure(p);
    if(modal_tool_overlay){p.save();modal_tool_overlay(p);p.restore();}
}
void Canvas::paint_measure(QPainter& painter){
    const auto area=drawable_rect();const auto origin=viewport_origin(zoom_)+pan_-area.topLeft();
    painter.save();painter.setPen(Qt::black);
    painter.fillRect(QRect(0,0,width(),area.y()),Qt::white);
    painter.fillRect(QRect(0,area.y(),area.x(),area.height()),Qt::white);
    const auto native=native_viewport_projection();
    for(int axis=0;axis<2;++axis){
        const QRect strip=axis?QRect(0,area.y(),area.x(),area.height()):QRect(area.x(),0,area.width(),area.y());
        if(strip.isEmpty())continue;
        painter.save();painter.setClipRect(strip);
        painter.drawRect(strip.adjusted(0,0,-1,-1));
        try{
            retas::RulerAxis ruler;ruler.origin=document->grid.position[std::size_t(axis)];ruler.dpi=document->data.base.dialog_dpi;
            ruler.extent=axis?area.height():area.width();ruler.scale=zoom_;ruler.offset=axis?origin.y():origin.x();
            ruler.native_zoom_units=native?std::optional<int>(native->zoom_units()):std::nullopt;
            for(const auto tick:retas::ruler_ticks(ruler)){
                const int position=(axis?strip.y():strip.x())+tick.position;
                if(axis)painter.drawLine(strip.right()-tick.length+1,position,strip.right(),position);
                else painter.drawLine(position,strip.bottom()-tick.length+1,position,strip.bottom());
                if(!tick.major)continue;
                const QString label=QString::number(tick.millimeters);
                if(axis)painter.drawText(QRectF(strip.x(),position+2,strip.width(),painter.fontMetrics().height()),Qt::AlignHCenter|Qt::AlignTop,label);
                else painter.drawText(QRectF(position+4,strip.y(),painter.fontMetrics().horizontalAdvance(label)+1,strip.height()),Qt::AlignLeft|Qt::AlignVCenter,label);
            }
        }catch(const std::exception&){/* Unsupported ruler input must not interrupt artwork rendering. */}
        painter.restore();
    }
    painter.restore();
}
void Canvas::resizeEvent(QResizeEvent*){
    const QPointer<Canvas> alive(this);if(text_session_||light_move_session_||layer_move_session_||guide_create_session_||guide_edit_session_)cancel_gesture();
    if(alive&&initial_fit_)fit();
}
std::shared_ptr<retas::Document> Canvas::gesture_document() const {
    if(const auto text=text_gesture_document())return text;
    return rect_session_?rect_session_->owner:trace_session_?trace_gesture_document():lasso_session_?lasso_session_->owner:guide_edit_session_?guide_edit_session_->owner:guide_create_session_?guide_create_session_->owner:before_?before_->owner:spuit_session_?spuit_session_->owner:filter_tool_session_?filter_tool_session_->owner:fill_document_?fill_document_:document;
}
void Canvas::end_spuit(){spuit_session_.reset();++spuit_serial_;}
void Canvas::sample_spuit(QPointF point,Qt::KeyboardModifiers modifiers){
    if(!spuit_session_)return;
    if(!document||document!=spuit_session_->owner||tool!=spuit_session_->tool||(spuit_session_->borrowed&&!(modifiers&Qt::AltModifier))){end_spuit();return;}
    const auto owner=document;const auto serial=spuit_serial_;const QPointer<Canvas> alive(this);
    const auto notify=color_picked;const auto report=error;const auto light=light_table_color_at;const auto light_display=light_table_render_items;
    try{
        if(!std::isfinite(point.x())||!std::isfinite(point.y()))throw std::invalid_argument("取色坐标无效。");
        if(spuit_settings.get_from==1){
            const auto* plane=owner->data.active_plane();
            if(!plane||!plane->common.flags[1]||!owner->data.layers[std::size_t(owner->data.current_layer)].common.flags[1]
                ||((plane->family&0xf0000000u)==0x40000000u&&plane->family!=0x40000002u))
                throw std::invalid_argument("没有可取色的当前平面。");
        }
        const auto source=(modifiers&Qt::ShiftModifier)?3:spuit_settings.get_from;
        retas::SpuitSample result;
        if(source==0||source==1)result=retas::sample_spuit_planes(owner->data,static_cast<retas::SpuitSource>(source),{point.x(),point.y()},use_alpha,PreferenceSettings().value("VecAntiAlias",1).toInt()!=0);
        else if(source==2){
            // sub_56E130 reads the pre-ColorCheck render: Cel + LightTable;
            // ColorCheck temporarily removes the Light Table. Viewport grid,
            // selection outlines and gesture previews are not part of it.
            const auto x=std::trunc(point.x()),y=std::trunc(point.y());
            const auto preview_serial=preview_serial_,generation=owner->state_generation();
            auto items=!color_check_&&light_display?light_display():std::vector<LightTableRenderItem>{};
            if(!alive||!spuit_session_||spuit_serial_!=serial)return;
            if(document!=owner||tool!=spuit_session_->tool){end_spuit();return;}
            if(preview_serial_!=preview_serial||owner->state_generation()!=generation)return;
            const auto& display=color_check_?color_check_source_cached_:cached_;
            if(x>=0&&y>=0&&x<display.width()&&y<display.height()){
                auto color=display.pixel(int(x),int(y));
                if(preview_scene_&&!color_check_)color=compose_native_preview(QRect(int(x),int(y),1,1),items,false).pixel(0,0);
                else if(!items.empty()){
                    QImage sample(1,1,QImage::Format_ARGB32);sample.fill(qRgba(255,255,255,0));
                    QPainter painter(&sample);painter.translate(-x,-y);
                    painter.drawImage(QPoint(int(x),int(y)),light_table_image(QRect(int(x),int(y),1,1),items,false));painter.drawImage(QPoint(0,0),display);painter.end();
                    color=sample.pixel(0,0);
                }
                result.color=retas::Pixel::rgba8(qRed(color),qGreen(color),qBlue(color),qAlpha(color));
                if(!result.color->a){
                    // sub_45F350 first resolves a mask-plane background,
                    // then transparent-view color, then visible background color.
                    if(const auto* current=owner->data.active_plane();current&&current->common.opacity_mode==4)
                        result.color=retas::Pixel::rgba8(0,0,0,0);
                    else if(transparent_view&&!color_check_){const auto value=PreferenceSettings().value("PrefInfo/TransColor",qulonglong(0xffffffffffff0000ull)).toULongLong();result.color=retas::Pixel{std::uint16_t(value),std::uint16_t(value>>16),std::uint16_t(value>>32),std::uint16_t(value>>48)};}
                    else {
                        bool background=false;
                        for(auto layer=owner->data.layers.rbegin();layer!=owner->data.layers.rend();++layer){
                            if(!layer->common.flags[1]||!(layer->family&0x04000000u))continue;
                            const auto packed=layer->common.color;
                            result.color=retas::Pixel::rgba8((packed>>8)&255,(packed>>24)&255,(packed>>40)&255,(packed>>56)&255);
                            background=true;break;
                        }
                        if(!background&&!use_alpha)result.color=retas::Pixel::rgba8(255,255,255);
                    }
                }
            }
        }else if(source==3){
            const auto sampled=light?light(point):std::optional<retas::Pixel>{};
            if(!alive||!spuit_session_||spuit_serial_!=serial)return;
            if(document!=owner||tool!=spuit_session_->tool){end_spuit();return;}
            result.color=sampled.value_or(retas::Pixel::rgba8(255,255,255));
        }else throw std::invalid_argument("取样来源无效，请重新选择。");
        if(!result.error.empty())throw std::runtime_error(result.error);
        if(result.color){if(!use_alpha)result.color->a=65535;if(notify)notify(*result.color);}
    }catch(const std::exception& exception){
        if(alive&&spuit_serial_==serial)end_spuit();
        report_if_alive(alive,report,QString::fromUtf8(exception.what()));
    }catch(...){
        if(alive&&spuit_serial_==serial)end_spuit();
        report_if_alive(alive,report,"取色回调未能完成。");
    }
}
retas::FilterToolRangeSettings Canvas::filter_tool_range(const std::string& tool) const {
    if(tool=="LSMT"){
        const auto& t=line_smooth_settings;
        return {t.pen_type,t.pen_width_mm,t.pen_width_px,t.pressure_on,t.sync_view_scale};
    }
    if(tool=="JINT")return joint_line_settings.range;
    if(tool=="LVOL")return line_volume_settings.range;
    if(tool=="BLUR")return blur_tool_settings.range;
    if(tool=="DUST")return dust_tool_settings.range;
    if(tool=="CLFL"){
        const auto& s=fill_settings.close_fill;
        return {s.pen_type,s.pen_width_mm,s.pen_width_px,s.pressure_on,s.sync_view_scale};
    }
    return line_color_settings;
}
bool Canvas::filter_tool_target_supported(const std::string& tool) const {
    if(!document)return false;
    if(tool=="LCOL"){
        const auto& data=document->data;if(!retas::can_change_line_color(data))return false;
        const auto& layer=data.layers[std::size_t(data.current_layer)];const auto* plane=data.active_plane();
        return layer.common.flags[1]&&!layer.common.flags[0]&&plane&&plane->common.flags[1];
    }
    if(tool=="LSMT")return retas::can_stylos_line_smooth(document->data);
    if(tool=="JINT")return retas::can_apply_joint_line(document->data,filter_tool_session_&&filter_tool_session_->tool=="JINT"?filter_tool_session_->joint_line:joint_line_settings);
    if(tool=="LVOL")return retas::can_apply_line_volume(document->data,line_volume_settings);
    if(tool=="CLFL"){
        const auto& data=document->data;
        if(data.current_layer<0||data.current_layer>=int(data.layers.size()))return false;
        const auto& layer=data.layers[std::size_t(data.current_layer)];const auto* plane=data.active_plane();
        return !layer.opaque&&layer.common.flags[1]&&(!(layer.family&0x40000000u)||layer.family==0x40002000u)
            &&plane&&!plane->opaque&&plane->common.flags[1]
            &&((plane->raster&&(plane->family&0xf0000000u)==0x10000000u&&retas::raster_stroke_surface_supported(*plane->raster))
               ||(!plane->raster&&(layer.family==0x21200000u||layer.family==0x20800000u)&&(plane->family==0x22100001u||plane->family==0x22100002u)));
    }
    if(tool=="BLUR"||tool=="DUST")return retas::can_apply_filter_tool(document->data,
        tool=="BLUR"?retas::FilterToolKind::Blur:retas::FilterToolKind::Dust);
    return false;
}
void Canvas::detach_filter_temporary() noexcept{
    if(!filter_tool_session_)return;
    const auto& session=*filter_tool_session_;
    if(session.cleared&&session.owner->attached_temporary_generation()==session.attached_generation)
        session.owner->publish_attached_temporary_layers(session.cleared);
}
bool Canvas::filter_tool_target_matches() const {
    if(!filter_tool_session_||tool!=filter_tool_session_->selected_tool)return false;
    const auto& s=*filter_tool_session_;
    if(!document||document!=s.owner||document->state_generation()!=s.generation
       ||filter_tool_range(s.tool).pen_type!=s.pen_type
       ||!filter_tool_target_supported(s.tool)||document->data.current_layer!=s.layer
       ||size()!=s.viewport_size||document_to_viewport()!=s.viewport)return false;
    const auto& layer=document->data.layers[std::size_t(s.layer)];
    if(s.stylos_drawing_range){
        if(s.tool!="LSMT"&&layer.current_plane!=s.plane)return false;
        const auto geometry=retas::vector_temporary_detail::common(*document,layer.common);
        const QSize carrier{geometry.width,geometry.height};
        if(s.attached_generation!=document->attached_temporary_generation())return false;
        return layer_origin(layer,carrier.width(),carrier.height())==s.origin&&s.target_size==carrier&&layer.common.resolution==s.resolution;
    }
    if(layer.current_plane!=s.plane)return false;
    const auto& plane=layer.planes[std::size_t(s.plane)];const auto* raster=plane.raster?&*plane.raster:nullptr;
    const bool owner_scope=s.tool=="BLUR"||s.tool=="DUST"||s.tool=="LVOL"||s.tool=="LCOL"||s.tool=="JINT"||s.tool=="LSMT";
    if(fill_origin(layer,plane)!=s.origin||QSize(raster&&!owner_scope?raster->width:layer.common.width,raster&&!owner_scope?raster->height:layer.common.height)!=s.target_size
       ||(raster?raster->depth:layer.common.depth)!=s.depth||(raster&&!owner_scope?raster->resolution:layer.common.resolution)!=s.resolution||plane.family!=s.family
       ||plane.common.opacity_mode!=s.mode)return false;
    return document->region_selection==s.selection_state&&document->region_selection_generation()==s.selection_generation;
}
void Canvas::begin_filter_tool(QPointF point,qreal pressure,Qt::KeyboardModifiers modifiers,const std::string& tool){
    if(!filter_tool_target_supported(tool))throw std::invalid_argument("当前平面不支持所选范围工具。");
    const auto settings=filter_tool_range(tool);
    const auto initial_generation=document->attached_temporary_generation();
    const auto source_owner=document;
    if(settings.pen_type<0||settings.pen_type>3)throw std::invalid_argument("作用范围模式无效。");
    if(!std::isfinite(point.x())||!std::isfinite(point.y())||!std::isfinite(pressure))throw std::invalid_argument("范围输入坐标或笔压无效。");
    const auto& layer=document->data.layers.at(std::size_t(document->data.current_layer));
    const auto* plane=document->data.active_plane();const auto* raster=tool!="LSMT"&&plane&&plane->raster?&*plane->raster:nullptr;
    const bool owner_scope=tool=="BLUR"||tool=="DUST"||tool=="LVOL"||tool=="LCOL"||tool=="JINT"||tool=="LSMT";
    const bool drawing_range=tool=="LSMT"||((tool=="LVOL"||tool=="JINT")&&retas::stylos_filter_detail::is_drawing(document->data));
    const auto carrier=drawing_range?retas::vector_temporary_detail::common(*document,layer.common):retas::CommonElement{};
    const int target_width=drawing_range?carrier.width:raster&&!owner_scope?raster->width:layer.common.width;
    const int target_height=drawing_range?carrier.height:raster&&!owner_scope?raster->height:layer.common.height;
    const double resolution=raster&&!owner_scope?raster->resolution:layer.common.resolution;
    const auto origin=drawing_range?layer_origin(layer,target_width,target_height):fill_origin(layer,*plane);
    if(!origin)throw std::invalid_argument("范围目标坐标超出支持范围。");
    const bool metric=fill_settings.use_mm_for_tools!=0;
    if(settings.pen_type==0&&(metric?(!std::isfinite(settings.pen_width_mm)||settings.pen_width_mm<0.1||settings.pen_width_mm>20)
             :(settings.pen_width_px<1||settings.pen_width_px>200)))throw std::invalid_argument("范围笔宽超出支持范围。");
    if(!std::isfinite(resolution)||resolution<=0)throw std::invalid_argument("范围目标分辨率无效。");
    // sub_57C280 materializes a float radius in sixteenth-pixel coordinates.
    double radius16=settings.pen_type==0?(metric?resolution*16.0*settings.pen_width_mm/50.8:settings.pen_width_px*8.0):8.0;
    if(settings.sync_view_scale)radius16/=zoom_;
    const double width=double(static_cast<float>(radius16))/8.0;
    if(!std::isfinite(width)||width<=0)throw std::invalid_argument("范围笔宽或倍率无效。");
    FilterToolSession session;
    session.tool=tool;session.selected_tool=this->tool;
    session.stylos_drawing_range=drawing_range;
    if(tool=="JINT"){session.joint_line=joint_line_settings;session.joint_line_metric=metric;}
    session.pen_type=settings.pen_type;session.anchor=session.tip=settings.pen_type==1?QPointF(std::floor(point.x()),std::floor(point.y())):point;session.pointer_down=true;
    session.owner=document;session.generation=document->state_generation();
    session.layer=document->data.current_layer;session.plane=layer.current_plane;
    session.depth=raster?raster->depth:layer.common.depth;session.mode=plane?plane->common.opacity_mode:0;session.family=plane?plane->family:0;
    session.origin=*origin;session.target_size={target_width,target_height};session.resolution=resolution;
    session.width=std::min(width,2.0*std::hypot(double(target_width),double(target_height)));
    session.pressure=settings.pressure_on!=0;session.viewport=document_to_viewport();session.viewport_size=size();session.selection=selection();session.selection_state=document->region_selection;session.selection_generation=document->region_selection_generation();
    const bool stylos_brush=settings.pen_type==0&&(tool=="LSMT"||
        (document->data.dga&&(tool=="JINT"||tool=="LVOL")&&(layer.family==0x22100000||layer.family==0x24400000)));
    if(stylos_brush){
        session.temporary_origin={carrier.x,carrier.y};
        session.stamp_backing=std::make_shared<retas::Raster>(target_width,target_height,1,carrier.resolution);
        const auto local=point-QPointF(*origin);
        int zoom_units=4096;
        if(settings.sync_view_scale){
            const auto viewport=native_viewport_projection();
            if(!viewport)throw std::invalid_argument("范围笔需要原生画布视图");
            zoom_units=viewport->zoom_units();
        }
        const auto mapped=retas::remap_pressure(*pressure_setting,pressure,tablet_active_?retas::PressureInputSource::Tablet:retas::PressureInputSource::Mouse);
        session.stylos_brush.emplace(retas::ContinuousViewPoint{local.x(),local.y()},mapped,settings,metric,resolution,zoom_units,stylos_platform);
    }
    session.mask=retas::BinaryMask(target_width,target_height);
    if(drawing_range){
        if(document!=source_owner||initial_generation!=document->attached_temporary_generation())throw std::logic_error("作用范围的临时图层已改变");
        if(settings.pen_type==0){
            session.cleared=retas::vector_temporary_detail::cleared(*document,carrier,1,false);
            if(document!=source_owner||initial_generation!=document->attached_temporary_generation())
                throw std::logic_error("范围笔开始期间临时图层已改变");
            document->publish_attached_temporary_layers(session.cleared);
        }
        session.attached_generation=document->attached_temporary_generation();
    }
    filter_tool_session_=std::make_shared<FilterToolSession>(std::move(session));drawing_=true;gesture_damage_={};previous_pressure_=pressure;
    if(settings.pen_type==0){if(!stylos_brush)add_filter_tool_segment(point,point,pressure,pressure);}
    else if(settings.pen_type>=2){
        append_filter_tool_point(point,modifiers);
        // The original point-list helper keeps SetCapture until finalization,
        // so hover and subsequent clicks still arrive outside the canvas.
        grabMouse();
    }
    else update();
}
QPointF Canvas::filter_tool_polygon_point(QPointF point,Qt::KeyboardModifiers modifiers) const{
    if(!std::isfinite(point.x())||!std::isfinite(point.y()))throw std::invalid_argument("范围输入坐标无效。");
    const auto& session=*filter_tool_session_;
    // sub_555FE0: helper's fixed 1-unit preview width controls the polygon
    // half-pixel offset. It is independent of provider PenWidth.
    const double half=session.pen_type==2&&(int(1.0/zoom_)%2)?0.5:0.0;
    auto normalized=session.viewport.map(QPointF(std::floor(point.x())+half,std::floor(point.y())+half));
    if(!session.points.empty()&&session.stylos_drawing_range&&stylos_angle_shift(modifiers))
        normalized=constrain_tool_angle(session.points.back(),normalized,-1,stylos_platform);
    else if(!session.points.empty()&&!session.stylos_drawing_range&&(modifiers&Qt::ShiftModifier)){
        const auto anchor=session.points.back(),delta=normalized-anchor;
        const auto distance=std::hypot(delta.x(),delta.y());
        if(!std::isfinite(distance))throw std::invalid_argument("范围输入坐标超出支持范围。");
        if(distance>0){
            auto angle=std::atan2(delta.y(),delta.x());if(angle<0)angle+=2*std::numbers::pi;
            const int direction=int((angle+std::numbers::pi/8)/(std::numbers::pi/4))%8;
            constexpr std::array<QPoint,8> directions{QPoint(1,0),QPoint(1,1),QPoint(0,1),QPoint(-1,1),QPoint(-1,0),QPoint(-1,-1),QPoint(0,-1),QPoint(1,-1)};
            const auto axis=directions[direction];
            const auto component=direction%2?std::trunc(distance/std::numbers::sqrt2):distance;
            normalized=anchor+QPointF(axis)*component;
        }
    }
    if(!std::isfinite(normalized.x())||!std::isfinite(normalized.y()))throw std::invalid_argument("范围输入坐标超出支持范围。");
    return normalized;
}
bool Canvas::append_filter_tool_point(QPointF point,Qt::KeyboardModifiers modifiers){
    auto& session=*filter_tool_session_;
    const auto normalized=filter_tool_polygon_point(point,modifiers);session.tip=normalized;
    if(!session.points.empty()){
        const auto previous=session.points.back();
        if(retas::numeric_detail::native_point_axis_matches(previous.x(),normalized.x())&&
           retas::numeric_detail::native_point_axis_matches(previous.y(),normalized.y())){update();return true;}
        if(session.pen_type==2){
            const auto first=normalized-session.points.front();
            // Stylos 55D420 closes against the first accepted client point.
            if(std::hypot(first.x(),first.y())<=8.0)return false;
        }
    }
    session.points.push_back(normalized);update();return true;
}
void Canvas::continue_filter_tool(QPointF point,Qt::KeyboardModifiers modifiers,bool double_click){
    if(!filter_tool_target_matches())throw std::runtime_error("范围工具的目标、选区或视图已改变，手势已取消。");
    filter_tool_session_->pointer_down=true;
    if(double_click||!append_filter_tool_point(point,modifiers))commit_filter_tool(point,1,modifiers);
}
void Canvas::back_filter_tool_point(){
    if(!filter_tool_target_matches())throw std::runtime_error("范围工具的目标、选区或视图已改变，手势已取消。");
    if(filter_tool_session_->points.size()>1){filter_tool_session_->points.pop_back();update();}
    else cancel_gesture();
}
bool Canvas::change_filter_tool_mode(const std::string& tag,int pen_type){
    if(filter_tool_session_&&filter_tool_session_->tool==tag&&filter_tool_session_->pen_type!=pen_type){
        if(filter_tool_session_->pen_type>=2&&pen_type>=2&&pen_type<=3)
            filter_tool_session_->pen_type=pen_type; // Native helper mode change retains its ring/capture.
        else {const QPointer<Canvas> alive(this);cancel_gesture();if(!alive)return false;}
    }
    return true;
}
void Canvas::set_line_color_settings(retas::LineColorSettings settings){
    const auto serial=++filter_settings_serial_[0];
    if(!change_filter_tool_mode("LCOL",settings.pen_type))return;
    if(filter_settings_serial_[0]!=serial)return;
    line_color_settings=settings;
}
void Canvas::set_line_smooth_settings(retas::LineSmoothToolSettings settings){
    const auto serial=++filter_settings_serial_[6];
    if(!change_filter_tool_mode("LSMT",settings.pen_type)||filter_settings_serial_[6]!=serial)return;
    line_smooth_settings=settings;update_drawing_cursor();
}
void Canvas::set_joint_line_settings(retas::JointLineSettings settings){
    const auto serial=++filter_settings_serial_[5];
    if(!change_filter_tool_mode("JINT",settings.range.pen_type))return;
    if(filter_settings_serial_[5]!=serial)return;
    joint_line_settings=settings;update_drawing_cursor();
}
void Canvas::set_line_volume_settings(retas::LineVolumeSettings settings){
    const auto serial=++filter_settings_serial_[4];
    if(!change_filter_tool_mode("LVOL",settings.range.pen_type))return;
    if(filter_settings_serial_[4]!=serial)return;
    line_volume_settings=settings;update_drawing_cursor();
}
void Canvas::set_fill_settings(retas::FillSettings settings){
    const auto serial=++filter_settings_serial_[3];
    if(!change_filter_tool_mode("CLFL",settings.close_fill.pen_type))return;
    if(filter_settings_serial_[3]!=serial)return;
    fill_settings=std::move(settings);
}
void Canvas::set_filter_tool_settings(retas::FilterToolKind kind,retas::FilterToolSettings settings){
    const auto index=kind==retas::FilterToolKind::Blur?1:2;
    const auto serial=++filter_settings_serial_[index];
    if(!change_filter_tool_mode(kind==retas::FilterToolKind::Blur?"BLUR":"DUST",settings.range.pen_type))return;
    if(filter_settings_serial_[index]!=serial)return;
    (kind==retas::FilterToolKind::Blur?blur_tool_settings:dust_tool_settings)=settings;
}
void Canvas::add_filter_tool_segment(QPointF from,QPointF to,qreal from_pressure,qreal to_pressure,bool release){
    if(!std::isfinite(from.x())||!std::isfinite(from.y())||!std::isfinite(to.x())||!std::isfinite(to.y())
       ||!std::isfinite(from_pressure)||!std::isfinite(to_pressure))throw std::invalid_argument("范围输入坐标或笔压无效。");
    const auto operation=filter_tool_session_;auto& s=*operation;
    if(s.stylos_brush){
        const auto local=to-QPointF(s.origin);
        const auto mapped=release?0.:retas::stylos_drag_pressure(retas::remap_pressure(*pressure_setting,to_pressure,
            tablet_active_?retas::PressureInputSource::Tablet:retas::PressureInputSource::Mouse));
        const auto r=s.stylos_brush->append(s.mask,{local.x(),local.y()},mapped,release);
        if(!r.width||!r.height)return;
        const QRect damage(r.x,r.y,r.width,r.height);
        s.bounds=s.bounds.united(damage.adjusted(-1,-1,1,1));
        if(!release){
            if(s.stamp_backing.use_count()>1)s.stamp_backing=std::make_shared<retas::Raster>(*s.stamp_backing);
            for(int ty=r.y/256;ty<=(r.y+r.height-1)/256;++ty)for(int tx=r.x/256;tx<=(r.x+r.width-1)/256;++tx){
                if(!s.mask.block_present(tx,ty))continue;
                auto& tile=s.stamp_backing->tiles[{tx,ty}];
                if(!tile)tile=std::make_shared<retas::Bytes>(8192,0);
                else if(tile.use_count()>1)tile=std::make_shared<retas::Bytes>(*tile);
                const auto clipped=damage.intersected(QRect(tx*256,ty*256,256,256));
                for(int y=clipped.top();y<=clipped.bottom();++y)for(int x=clipped.left();x<=clipped.right();++x)
                    if(s.mask.test(x,y))(*tile)[(y%256)*32+(x%256)/8]|=std::uint8_t(0x80u>>(x%8));
            }
            if(s.cleared){
                const auto held=retas::vector_temporary_detail::held(*s.cleared,s.stamp_backing);
                if(operation!=filter_tool_session_)return;
                if(s.attached_generation!=document->attached_temporary_generation())throw std::logic_error("范围预览的临时图层已改变");
                document->publish_attached_temporary_layers(held);
                s.attached_generation=document->attached_temporary_generation();
            }
            const auto region=damage.translated(s.temporary_origin).intersected(cached_.rect());
            if(!region.isEmpty()){
                const auto& owner=document->data.layers.at(std::size_t(s.layer));
                retas::DrawingPreviewMask overlay{s.stamp_backing,owner.common.runtime_identity,0xffff0000ffff0000ull,
                    s.temporary_origin.x(),s.temporary_origin.y(),false,true,50};
                try{
                    auto rendered=prepare_preview_data(document,document->data,{},region,color_check_,&overlay);
                    prepare_preview_write(rendered);publish_preview(std::move(rendered),false);
                    s.stamp_damage=s.stamp_damage.united(region);
                }catch(const retas::UnsupportedPreview&){
                    s.preview.push_back({from,to,s.width,s.width});
                }
                update(document_to_viewport().mapRect(QRectF(region)).toAlignedRect().adjusted(-2,-2,2,2));
            }
        }
        return;
    }
    // CFilterTool passes pressure as float; it does not use Brush's 255-step LUT.
    const auto width=[&](qreal pressure){return s.width*(s.pressure?double(std::clamp(static_cast<float>(pressure),0.0f,1.0f)):1.0);};
    const auto a=width(from_pressure),b=width(to_pressure);
    const auto damage=mask_segment(s.mask,from-QPointF(s.origin),to-QPointF(s.origin),a,b,
        (s.tool=="LVOL"||s.tool=="JINT"||s.tool=="LSMT")?retas::capacity::bytes:std::numeric_limits<std::uint64_t>::max());
    if(!damage.isValid())return;
    s.bounds=s.bounds.isValid()?s.bounds.united(damage):damage;
    s.preview.push_back({from,to,a,b});
    update(document_to_viewport().mapRect(QRectF(damage.translated(s.origin))).toAlignedRect().adjusted(-3,-3,3,3));
}
void Canvas::finish_filter_tool(QPointF point,qreal pressure,Qt::KeyboardModifiers modifiers){
    if(!filter_tool_target_matches())throw std::runtime_error("范围工具的目标、选区或视图已改变，手势已取消。");
    auto& session=*filter_tool_session_;session.pointer_down=false;
    if(session.pen_type==2){session.tip=filter_tool_polygon_point(point,modifiers);update();return;}
    if(session.pen_type==3)append_filter_tool_point(point,modifiers);
    commit_filter_tool(point,pressure,modifiers);
}
void Canvas::commit_filter_tool(QPointF point,qreal pressure,Qt::KeyboardModifiers modifiers){
    if(!filter_tool_target_matches())throw std::runtime_error("范围工具的目标、选区或视图已改变，手势已取消。");
    const auto current_filter=filter_tool_session_;auto& geometry=*current_filter;
    if(geometry.rotated_rectangle){
        const auto box=screen_range_rectangle(geometry.anchor,geometry.tip);
        geometry.points={box.topLeft(),box.topRight(),box.bottomRight(),box.bottomLeft()};
    }
    const bool axis_rectangle=geometry.pen_type==1&&!geometry.rotated_rectangle;
    if(axis_rectangle){
        if(!std::isfinite(point.x())||!std::isfinite(point.y()))throw std::invalid_argument("范围输入坐标无效。");
        const auto from=geometry.anchor-QPointF(geometry.origin),to=point-QPointF(geometry.origin);
        // sub_57C4A0 -> RCRect::Pt2Rect: truncate target-local coordinates;
        // min/max are half-open, with +1 only when the two coordinates coincide.
        const auto x0=std::trunc(from.x()),x1=std::trunc(to.x()),y0=std::trunc(from.y()),y1=std::trunc(to.y());
        const auto left=int(std::clamp(std::min(x0,x1),0.0,double(geometry.target_size.width())));
        const auto top=int(std::clamp(std::min(y0,y1),0.0,double(geometry.target_size.height())));
        const auto right=int(std::clamp(std::max(x0,x1)+(x0==x1),0.0,double(geometry.target_size.width())));
        const auto bottom=int(std::clamp(std::max(y0,y1)+(y0==y1),0.0,double(geometry.target_size.height())));
        geometry.bounds=QRect(left,top,right-left,bottom-top);
        // These tools can use the rectangle as their gate directly. Avoid
        // filling its full mask before selection and core budget clipping.
        if(geometry.tool=="CLFL")for(int y=top;y<bottom;++y)for(int x=left;x<right;++x)geometry.mask.set(x,y);
    }else if(geometry.pen_type>=2||geometry.rotated_rectangle){
        if(geometry.points.size()<3){cancel_gesture();return;}
        const auto inverse=geometry.viewport.inverted();std::vector<QPoint> points;points.reserve(geometry.points.size());
        for(const auto& vertex:geometry.points){
            const auto local=(geometry.rotated_rectangle?document_point(vertex):inverse.map(vertex))-QPointF(geometry.origin);
            const auto x=std::trunc(local.x()),y=std::trunc(local.y());
            if(!std::isfinite(x)||!std::isfinite(y)||x<=std::numeric_limits<int>::min()||x>=std::numeric_limits<int>::max()
                ||y<=std::numeric_limits<int>::min()||y>=std::numeric_limits<int>::max())throw std::invalid_argument("多边形坐标超出支持范围。");
            points.emplace_back(int(x),int(y));
        }
        {
            // 57CDF0 passes the complete vertex bbox (max + 1), not the
            // extent of the filled pixels; even a degenerate mask can run.
            int left=points.front().x(),right=left,top=points.front().y(),bottom=top;
            for(const auto p:points){left=std::min(left,p.x());right=std::max(right,p.x());top=std::min(top,p.y());bottom=std::max(bottom,p.y());}
            const auto x0=std::clamp(left,0,geometry.target_size.width()),y0=std::clamp(top,0,geometry.target_size.height());
            // Stylos 57E6A0 passes PolygonBox directly for transformed rectangles.
            const int extra=geometry.rotated_rectangle?0:1;
            const auto x1=std::clamp(right+extra,0,geometry.target_size.width()),y1=std::clamp(bottom+extra,0,geometry.target_size.height());
            geometry.bounds=QRect(x0,y0,x1-x0,y1-y0);
            if(std::uint64_t(x1-x0)*std::uint64_t(y1-y0)>retas::capacity::bytes)
                throw std::invalid_argument("作用范围过大，请分段操作或缩小范围。");
            polygon_mask(geometry.mask,points,INT64_MAX);
        }
    }else if(geometry.stylos_brush||point!=previous_)add_filter_tool_segment(previous_,point,previous_pressure_,pressure,true);
    if(current_filter!=filter_tool_session_)return;
    const auto& s=*current_filter;const auto owner=s.owner;const auto origin=s.origin;
    auto bounds=s.bounds;
    std::optional<retas::Rect> selected;
    std::optional<retas::RasterSelection> coverage;
    const auto& release_selection=s.selection;
    const auto release_state=s.selection_state.state;
    if(!s.stylos_drawing_range&&release_selection&&release_state!=retas::SelectionLayerState::FullPlane){
        const auto& r=*release_selection;
        const auto left=std::clamp<std::int64_t>(std::int64_t(r.x)-origin.x(),0,s.target_size.width());
        const auto top=std::clamp<std::int64_t>(std::int64_t(r.y)-origin.y(),0,s.target_size.height());
        const auto right=std::clamp<std::int64_t>(std::int64_t(r.x)+r.width-origin.x(),0,s.target_size.width());
        const auto bottom=std::clamp<std::int64_t>(std::int64_t(r.y)+r.height-origin.y(),0,s.target_size.height());
        const QRect local(int(left),int(top),int(std::max<std::int64_t>(0,right-left)),int(std::max<std::int64_t>(0,bottom-top)));
        selected=fill_rect(local);
        if(!bounds.intersects(local)){cancel_gesture();return;}
        const auto& layer=owner->data.layers.at(std::size_t(s.layer));
        const auto* plane=owner->data.active_plane();
        coverage=plane&&plane->raster&&s.tool!="BLUR"&&s.tool!="DUST"&&s.tool!="LVOL"&&s.tool!="LCOL"&&s.tool!="JINT"&&s.tool!="LSMT"?retas::raster_selection(*owner,layer,*plane->raster,retas::RasterSelectionSource::BackingSurface):
            owner_selection(owner->region_selection,{origin.x(),origin.y()},s.target_size.width(),s.target_size.height());
        // Only axis-aligned PenType1 recomputes the merged mask's extent.
        // Freehand and point-list finalizers retain their original work box.
        if(axis_rectangle){const auto tight=coverage->extent(fill_rect(bounds));bounds=QRect(tight.x,tight.y,tight.width,tight.height);}
    }
    if(!bounds.isValid()){cancel_gesture();return;}
    std::optional<retas::Document> prepared;
    const bool vector_joint=s.tool=="JINT"&&!owner->data.active_plane()->raster;
    const bool drawing_width=s.tool=="LVOL"&&s.stylos_drawing_range;
    if(s.tool!="DUST"&&s.tool!="LSMT"&&!vector_joint&&!drawing_width)prepared.emplace(*owner);
    auto& staged=prepared?*prepared:*owner;
    retas::FillResult result;
    if(s.tool=="CLFL"){
        // sub_58A600 reads the current color and provider at finalization;
        // Shift overrides IncludeFill only for this execution.
        auto settings=fill_settings.close_fill;
        if(modifiers&Qt::ShiftModifier)settings.include.mode=retas::IncludeFillMode::None;
        if(!staged.data.active_plane()->raster)result=retas::close_fill_vector_document(staged.data,s.mask,fill_rect(bounds),options.color,settings,coverage,{},axis_rectangle);
        else result=retas::close_fill_document(staged.data,s.mask,fill_rect(bounds),options.color,settings,coverage);
    }else if(s.tool=="JINT"){
        const auto work=axis_rectangle?bounds:s.bounds;
        // A native unselected rectangle ignores its reference mask, allowing
        // q in the inflated outer ring. A selected rectangle gates both ends
        // with the actual selection/rectangle intersection. Other forms keep
        // their pre-selection bbox and the completed mask.
        const auto endpoint_bounds=axis_rectangle&&selected?std::optional<retas::Rect>(fill_rect(bounds)):selected;
        const auto* mask=axis_rectangle?nullptr:&s.mask;
        const auto operation=s.stylos_drawing_range
            ?retas::execute_stylos_joint_line(*owner,s.joint_line,s.joint_line_metric,fill_rect(work),mask,{},stylos_platform)
            :vector_joint?retas::execute_joint_line(*owner,s.joint_line,s.joint_line_metric,fill_rect(work),mask,endpoint_bounds,{},retas::LineEditCaller::Tool,coverage)
            :retas::apply_joint_line(staged.data,s.joint_line,s.joint_line_metric,fill_rect(work),mask,endpoint_bounds,{},retas::LineEditCaller::Tool,coverage);
        result.storage_changed=operation.storage_changed;
        result.handled=operation.handled;result.changed=operation.performed;result.cancelled=operation.cancelled;
        result.changed_pixels=operation.changed_pixels;result.dirty=operation.dirty;result.error=operation.error;
    }else if(s.tool=="LSMT"){
        const auto operation=retas::execute_stylos_line_smooth(*owner,line_smooth_settings,fill_rect(bounds),
            axis_rectangle?nullptr:&s.mask,{}, {},stylos_platform);
        result.handled=operation.handled;result.changed=operation.performed;result.cancelled=operation.cancelled;
        result.storage_changed=operation.storage_changed;result.dirty=operation.dirty;result.error=operation.error;
    }else if(s.tool=="LVOL"){
        // Extent mode narrows its work rectangle to the selected extent;
        // freehand and point-list modes retain their original work bbox.
        // Pass the write clip without copying/scanning a potentially huge
        // sparse mask before the core's aggregate work-budget check.
        const auto work=axis_rectangle?bounds:s.bounds;
        const auto* mask=axis_rectangle?nullptr:&s.mask;
        const bool metric=fill_settings.use_mm_for_tools!=0;
        const auto operation=drawing_width
            ?retas::execute_stylos_line_volume(*owner,line_volume_settings,metric,fill_rect(work),mask,{},stylos_platform)
            :retas::apply_line_volume(staged.data,line_volume_settings,metric,fill_rect(work),mask,{}, {},retas::LineEditCaller::Tool,coverage);
        result.handled=operation.handled;result.changed=operation.performed;result.cancelled=operation.cancelled;
        result.changed_pixels=operation.changed_pixels;result.dirty=operation.dirty;result.error=operation.error;
    }else if(s.tool=="LCOL")result=retas::change_line_color_document(staged.data,options.color,fill_rect(bounds),axis_rectangle?nullptr:&s.mask,{},coverage);
    else if(s.tool=="DUST"){
        if(!filter_tool_target_matches())throw std::runtime_error("Dust target changed before publication");
        result=owner->apply_dust_tool(dust_tool_settings,fill_settings.use_mm_for_tools!=0,fill_rect(bounds),axis_rectangle?nullptr:&s.mask,{},coverage,"除尘");
    }else result=retas::apply_filter_tool(staged.data,retas::FilterToolKind::Blur,
        blur_tool_settings,fill_settings.use_mm_for_tools!=0,fill_rect(bounds),axis_rectangle?nullptr:&s.mask,{},coverage);
    if(current_filter!=filter_tool_session_)return;
    if(!result.handled)throw std::runtime_error(result.error);
    if(result.cancelled||(s.tool!="DUST"&&!result.changed&&!result.storage_changed&&!result.performed)){cancel_gesture();return;}
    const bool notify_modified=s.tool!="DUST"||result.performed;
    if(prepared){
        staged.adopt_current_selection(*owner);
        staged.commit(owner->data,s.tool=="CLFL"?"闭合填充":s.tool=="BLUR"?"模糊":s.tool=="LVOL"?"线宽":s.tool=="JINT"?"接线":"线色",retas::HistorySelection::PreserveCurrent);
        static_assert(std::is_nothrow_swappable_v<retas::Document>);std::swap(*owner,staged);
    }
    const auto left=std::int64_t(origin.x())+result.dirty.x;
    const auto top=std::int64_t(origin.y())+result.dirty.y;
    const auto page_edge=[](std::int64_t value,int limit){return int(std::clamp<std::int64_t>(value,0,limit));};
    const int x=page_edge(left,owner->data.base.width()),y=page_edge(top,owner->data.base.height());
    const QRect damage(x,y,page_edge(left+result.dirty.width,owner->data.base.width())-x,
        page_edge(top+result.dirty.height,owner->data.base.height())-y);
    const auto redraw=s.tool=="JINT"&&s.stylos_drawing_range&&!damage.isEmpty()?damage.adjusted(-2,-2,2,2):damage;
    const auto refresh_damage=redraw.united(s.stamp_damage);
    filter_tool_session_.reset();drawing_=false;const auto serial=++fill_session_serial_;
    const QPointer<Canvas> alive(this);const auto notify=pixels_changed;const auto notify_changed=changed;const auto report=error;
    if(QWidget::mouseGrabber()==this)releaseMouse();
    if(!alive||document!=owner||fill_session_serial_!=serial)return;
    update();
    try{refresh_region(refresh_damage);}catch(const std::exception& e){report_if_alive(alive,report,QString::fromUtf8(e.what()));}
    if(!alive||document!=owner||fill_session_serial_!=serial)return;
    if(notify)try{notify(damage);}catch(const std::exception& e){report_if_alive(alive,report,QString::fromUtf8(e.what()));}catch(...){}
    if(!alive||document!=owner||fill_session_serial_!=serial)return;
    if(notify_modified&&notify_changed)try{notify_changed();}catch(const std::exception& e){report_if_alive(alive,report,QString::fromUtf8(e.what()));}catch(...){}
}
bool Canvas::fill_target_matches() const {
    if(!document||document!=fill_document_||document->state_generation()!=fill_generation_||fill_layer_index_<0
        ||fill_layer_index_>=int(document->data.layers.size())
        ||document->data.current_layer!=fill_layer_index_
        ||document->region_selection_generation()!=fill_selection_generation_
        ||document->region_selection!=fill_region_selection_)return false;
    const auto& layer=document->data.layers[fill_layer_index_];
    if(layer.opaque||fill_plane_index_<0||fill_plane_index_>=int(layer.planes.size())
        ||layer.current_plane!=fill_plane_index_)return false;
    const auto& plane=layer.planes[fill_plane_index_];
    if(plane.opaque||(plane.raster?!retas::raster_stroke_surface_supported(*plane.raster):(!spread_fill_face_||(plane.family!=0x22100001&&plane.family!=0x22100002))))return false;
    return fill_origin(layer,plane)==fill_plane_origin_
        &&(plane.raster?plane.raster->resolution:layer.common.resolution)==fill_resolution_
        &&(!fill_selection_||(layer.common.resolution==fill_resolution_&&document->data.base.dpi==fill_resolution_))
        &&fill_target_size_==QSize(plane.raster?plane.raster->width:layer.common.width,plane.raster?plane.raster->height:layer.common.height);
}
QPointF Canvas::fill_local_point(QPointF point) const {return point-QPointF(fill_plane_origin_);}
int Canvas::spread_fill_width() const {
    double width=fill_use_mm_?spread_fill_session_.pen_width_mm*fill_resolution_/25.4
                             :double(spread_fill_session_.pen_width_px);
    if(!std::isfinite(width)||width<=0)throw std::invalid_argument("延伸填充的笔宽必须大于零。");
    const auto safe_max=std::max(1.0,2.0*std::hypot(double(fill_target_size_.width()),double(fill_target_size_.height())));
    return static_cast<int>(std::clamp(std::round(width),1.0,
                                      std::min(safe_max,double(std::numeric_limits<int>::max()-2))));
}
bool Canvas::apply_spread_fill_segment(QPointF from,QPointF to){
    if(!fill_target_matches())throw std::runtime_error("延伸填充的编辑目标已改变，本次手势已终止。");
    const auto local_from=fill_local_point(from),local_to=fill_local_point(to);
    if(local_from==local_to)return true;
    const auto serial=fill_session_serial_;
    const auto delay=undo_delay_ms(fill_settings.undo_time_seconds);
    const auto width=spread_fill_width();
    retas::BinaryMask scratch(fill_target_size_.width(),fill_target_size_.height());
    const auto scratch_damage=mask_segment(scratch,local_from,local_to,width,width);
    if(!scratch_damage.isValid())return true;
    const auto expansion=width+2;
    const auto clamp_lower=[](double value,int limit){
        if(value<=0)return 0;
        if(value>=limit)return limit;
        return static_cast<int>(std::floor(value));
    };
    const auto clamp_upper=[](double value,int limit){
        if(value<=0)return 0;
        if(value>=limit)return limit;
        return static_cast<int>(std::floor(value));
    };
    const int left=clamp_lower(std::min(local_from.x(),local_to.x())-expansion,fill_target_size_.width());
    const int top=clamp_lower(std::min(local_from.y(),local_to.y())-expansion,fill_target_size_.height());
    const int right=clamp_upper(std::max(local_from.x(),local_to.x())+1.0+expansion,fill_target_size_.width());
    const int bottom=clamp_upper(std::max(local_from.y(),local_to.y())+1.0+expansion,fill_target_size_.height());
    if(right<=left||bottom<=top)return true;
    // A held gesture may have committed its preceding aggregate already.
    // Acquire the next baseline before any mutation, never after a commit.
    if(!before_)before_=GestureBaseline{document,document->state_generation(),document->data,document->region_selection_generation()};
    auto result=spread_fill_face_?retas::spread_fill_vector_document(document->data,scratch,{left,top,right-left,bottom-top},
                                            *spread_fill_face_,spread_fill_session_,fill_selection_):
        retas::spread_fill_document(document->data,scratch,{left,top,right-left,bottom-top},spread_fill_sample_,spread_fill_session_,fill_selection_);
    if(!result.handled)throw std::runtime_error(result.error.empty()?"当前平面不支持延伸填充。":result.error);
    if(result.cancelled)throw std::runtime_error("延伸填充已取消。");
    if(!result.changed&&!result.storage_changed&&!result.performed)return true;
    spread_fill_changed_=true;spread_fill_pending_=true;
    spread_fill_timer_->start(delay);
    const QRect damage(result.dirty.x+fill_plane_origin_.x(),result.dirty.y+fill_plane_origin_.y(),
                       result.dirty.width,result.dirty.height);
    gesture_damage_=gesture_damage_.isValid()?gesture_damage_.united(damage):damage;
    refresh_region(damage);
    if(!damage.isEmpty()&&pixels_changed){
        const auto notify=pixels_changed;QPointer<Canvas> alive(this);
        try{notify(damage);}catch(...){
            if(alive&&serial==fill_session_serial_)throw;
            return false;
        }
        if(!alive)return false;
        if(serial!=fill_session_serial_)return false;
        if(!fill_target_matches()){cancel_gesture();return false;}
        return spread_fill_active_&&drawing_;
    }
    return true;
}
void Canvas::reset_fill_session(){
    ++fill_session_serial_;fill_document_.reset();spread_fill_active_=false;
    fill_layer_index_=-1;fill_plane_index_=-1;fill_plane_origin_={};fill_target_size_={};
    fill_resolution_=144;fill_use_mm_=false;fill_generation_=0;fill_selection_.reset();
    fill_region_selection_={};fill_selection_generation_=0;
    spread_fill_session_={};spread_fill_sample_={};spread_fill_face_.reset();previous_pressure_=1;
}
void Canvas::finish_spread_fill(QPointF){
    if(!drawing_||!spread_fill_active_)return;
    if(!fill_target_matches())throw std::runtime_error("延伸填充的编辑目标已改变，本次手势已终止。");
    drawing_=false;spread_fill_active_=false;
    // Native release ends capture only, even if a new press stopped the timer
    // and its subsequent moves made no changes to an existing aggregate.
    if(!spread_fill_pending_){before_.reset();reset_fill_session();}
}
void Canvas::flush_spread_fill(std::uint64_t* settled_generation){
    if(!spread_fill_pending_)return;
    spread_fill_timer_->stop();
    const bool same_target=fill_target_matches();
    if(!baseline_current()||!spread_fill_changed_||!fill_document_||document!=fill_document_
        ||fill_document_->state_generation()!=fill_generation_){
        // A replaced Canvas document is not the transaction owner. Restore
        // only that captured owner if no intervening committed edit changed it.
        if(baseline_current()&&document!=before_->owner)
            before_->owner->data=std::move(before_->data);
        before_.reset();drawing_=false;spread_fill_pending_=false;spread_fill_changed_=false;reset_fill_session();
        const auto report=error;QPointer<Canvas> alive(this);
        report_if_alive(alive,report,"延伸填充提交前编辑目标已改变，已停止创建旧目标的撤销记录。");
        return;
    }
    const auto owner=fill_document_;
    const auto damage=gesture_damage_;
    QString failure;bool committed=false;
    try{owner->commit(before_->data,"延伸填充",retas::HistorySelection::PreserveCurrent);committed=true;}
    catch(const std::exception& exception){failure=QString::fromUtf8(exception.what());}
    catch(...){failure="延伸填充提交失败，已恢复未提交像素。";}
    if(committed&&settled_generation)*settled_generation=owner->state_generation();
    if(!committed){
        owner->data=std::move(before_->data);drawing_=false;spread_fill_active_=false;
    }
    before_.reset();gesture_damage_={};spread_fill_pending_=false;spread_fill_changed_=false;
    // commit increments generation. Keep the captured sample, anchor and
    // settings while held; a new before_ is acquired before the next write.
    fill_generation_=owner->state_generation();
    if(!same_target||!spread_fill_active_||!drawing_||tool!="SPFL"){drawing_=false;reset_fill_session();}
    QPointer<Canvas> alive(this);const auto notify=pixels_changed;
    const auto notify_changed=changed;const auto report=error;
    if(!committed)try{refresh_region(damage);}catch(...){}
    if(!damage.isEmpty()&&notify)try{notify(damage);}catch(const std::exception& exception){
        report_if_alive(alive,report,QString::fromUtf8(exception.what()));
    }catch(...){}
    if(!alive)return;
    if(document!=owner)return;
    if(notify_changed)try{notify_changed();}catch(const std::exception& exception){
        report_if_alive(alive,report,QString::fromUtf8(exception.what()));
    }catch(...){}
    if(!committed)report_if_alive(alive,report,failure.isEmpty()?QString("延伸填充提交失败，已恢复未提交像素。"):failure);
}
bool Canvas::paint_at(QPointF from,QPointF to,qreal pressure){
    if(!baseline_current()||before_->owner!=document)throw std::runtime_error("绘制期间文档已改变，已终止旧手势。");
    if(before_->selection_generation!=document->region_selection_generation())
        throw std::runtime_error("绘制期间选区已改变，已终止旧手势并保留新的选区。");
    const QPointer<Canvas> alive(this);const auto serial=fill_session_serial_;const auto owner=before_->owner;
    const auto owns=[&]{return alive&&fill_session_serial_==serial&&drawing_&&baseline_current()&&before_->owner==owner&&document==owner;};
    auto* plane=document->data.active_plane();if(!plane||!plane->raster||!plane->raster->can_edit())throw std::runtime_error("当前平面尚不支持此绘制操作");
    auto settings=options;settings.eraser=tool=="ERAS";
    if(tool=="ABRS")settings.hardness=0;
    if(pressure_enabled&&(tool=="BRSH"||tool=="ABRS")){
        // The original pressure remapper indexes its identity/default LUT by
        // truncating pressure*255 before the tool consumes normalized pressure.
        const auto sample=std::isfinite(pressure)?std::clamp(double(pressure),0.0,1.0):0.0;
        const double remapped=int(sample*255.0)/255.0;
        settings.radius=std::max(0.5,settings.radius*remapped);
    }
    const auto& layer=document->data.layers[document->data.current_layer];
    const auto origin=fill_origin(layer,*plane);
    if(!origin)throw std::runtime_error("当前图层或平面的位置超出支持范围。");
    const auto local_from=from-*origin,local_to=to-*origin;
    const auto local_selection=retas::raster_selection(*document,layer,*plane->raster,
        retas::RasterSelectionSource::BackingSurface);
    if(!std::isfinite(settings.radius)||settings.radius<=0)
        throw std::runtime_error("笔刷半径超出支持范围。");
    const auto local_bounds=QRectF(local_from,local_to).normalized().adjusted(-settings.radius,-settings.radius,settings.radius,settings.radius);
    if(!local_bounds.intersects(QRectF(0,0,plane->raster->width,plane->raster->height)))return owns();
    for(const auto value:{local_bounds.left(),local_bounds.right(),local_bounds.top(),local_bounds.bottom()})
        if(!std::isfinite(value)||value<=std::numeric_limits<int>::min()||value>=std::numeric_limits<int>::max())
            throw std::runtime_error("笔画坐标超出支持范围。");
    if(!retas::paint_segment(*plane->raster,{local_from.x(),local_from.y()},{local_to.x(),local_to.y()},settings,local_selection))return owns();
    plane->pixels_changed=true;raster_gesture_changed_=true;
    const auto bounds=QRectF(from,to).normalized().adjusted(-settings.radius-2,-settings.radius-2,settings.radius+2,settings.radius+2).intersected(QRectF(cached_.rect())).toAlignedRect();
    const auto damage=bounds.intersected(cached_.rect());
    gesture_damage_=gesture_damage_.united(damage);
    refresh_region(damage);
    if(!owns())return false;
    if(!damage.isEmpty()&&pixels_changed){
        const auto notify=pixels_changed;
        try{notify(damage);}catch(...){if(owns())throw;}
        // A callback can cancel and begin another stroke on the same owner.
        // Neither old endpoint writes nor exception cleanup own that session.
        return owns();
    }
    return owns();
}
bool Canvas::settle_other_views(bool shared_phase){
    // Settle another view before taking a baseline or holding plane pointers.
    // Snapshot weak handles because notification callbacks may destroy views.
    const auto owner=document;QPointer<Canvas> alive(this);
    const auto entry_serial=fill_session_serial_;
    // A held SPFL continuation may intentionally arrive with its own pending
    // baseline. A caller that arrived idle must remain entirely idle, not
    // merely stop drawing: callbacks can start HAND, ZOOM or SPUI as well.
    const bool ready_on_entry=document_handoff_ready();
    const auto linked=[&](const QPointer<Canvas>& view){
        return view&&view!=this&&(view->gesture_document()==owner
            ||(shared_phase&&view->layer_move_session_&&view->layer_move_session_->phase==layer_move_phase));
    };
    const auto views=canvas_views;
    for(const auto& view:views){
        if(linked(view)
            &&(view->spread_fill_pending_||view->drawing_)){
            const auto other_serial=view->fill_session_serial_;
            view->flush_spread_fill();
            if(!alive)return false;
            if(document!=owner||fill_session_serial_!=entry_serial||drawing_||(ready_on_entry&&!document_handoff_ready()))return false;
            if(view&&(view->drawing_||view->spread_fill_pending_)){
                if(view->fill_session_serial_==other_serial){
                    view->cancel_gesture();
                }else if(linked(view)){
                    // A notification started a new edit. Do not cancel that
                    // session or take a competing baseline in this press.
                    return false;
                }
            }
            if(!alive)return false;
            if(document!=owner||fill_session_serial_!=entry_serial||drawing_||(ready_on_entry&&!document_handoff_ready()))return false;
            if(view&&(view->drawing_||view->spread_fill_pending_)
                &&linked(view))return false;
        }
    }
    // A settlement callback may start a gesture in an already visited view,
    // or create a new view absent from the weak-handle snapshot above.
    for(const auto& view:canvas_views)
        if(linked(view)&&(view->drawing_||view->spread_fill_pending_))return false;
    if(ready_on_entry&&!document_handoff_ready())return false;
    return true;
}
bool Canvas::settle_floating_content(){
    if(!document||!document->has_floating_selection())return true;
    if(!document_handoff_ready())return false;
    const QPointer<Canvas> alive(this);const auto owner=document;const auto serial=fill_session_serial_;const auto tag=tool;
    const EditTargetSnapshot target(*owner);
    const auto views=canvas_views;
    owner->finalize_floating_selection();const auto generation=owner->state_generation();
    const auto valid=[&]{return alive&&document==owner&&tool==tag&&fill_session_serial_==serial
        &&owner->state_generation()==generation&&target.matches(*owner)&&document_handoff_ready();};
    for(const auto& view:views){
        try{if(view&&view->document==owner)view->refresh();}
        catch(...){
            // A notification may destroy this caller or begin a new session
            // before throwing. Its old entry must not reach a catch on this.
            if(!valid())return false;
            throw;
        }
        if(!valid())return false;
    }
    for(const auto& view:canvas_views)if(view&&(view->document==owner||view->gesture_document()==owner)&&!view->document_handoff_ready())return false;
    return true;
}
void Canvas::end_pen_history_group(){
    pen_undo_timer_->stop();pen_history_.reset();
}
void Canvas::begin_pen_history(){
    const int interval=undo_delay_ms(fill_settings.undo_time_seconds);
    pen_undo_timer_->stop();pen_undo_timer_->setInterval(interval);
    if(!pen_history_)pen_history_=std::make_shared<retas::StylosPenHistoryGroup>();
}
void Canvas::begin(QPointF point,qreal pressure,Qt::MouseButton button,Qt::KeyboardModifiers modifiers){
    position_drawing_cursor(discrete_view_point(point).toPoint(),modifiers);
    const auto tool=pointer_tool(modifiers);
    if(tool!="PEN ")end_pen_history_group();
    const QPointer<Canvas> focused(this);setFocus();if(!focused)return;pan_start_=point;pan_before_=pan_;
    if(spread_fill_pending_&&!drawing_&&tool!="SPFL"){
        QPointer<Canvas> alive(this);flush_spread_fill();if(!alive)return;
    }
    if(button==Qt::LeftButton&&measure_visible_&&!contains_client(drawable_rect(),point)){
        try{begin_guide_create(point);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(guide_create_session_||guide_edit_session_)return;
    const bool temporary_hand=document_handoff_ready()&&(PreferenceSettings().value("PrefInfo/SpacekeyUsedHandtool",false).toBool()
        ?space_hand_down_:bool(modifiers&Qt::ControlModifier));
    if(button==Qt::MiddleButton||tool=="HAND"||temporary_hand){
        if(!settle_layer_move_view_change())return;
        pan_start_=discrete_view_point(point);pan_before_=pan_;pan_projection_=clamped_native_viewport_projection();
        if(pan_projection_){const auto area=drawable_rect();pan_before_=QPointF(pan_projection_->origin().x+area.x(),pan_projection_->origin().y+area.y())-viewport_origin(zoom_);}
        pan_button_=button;panning_=true;return;
    }
    if(button==Qt::RightButton&&lasso_session_){
        try{back_lasso_point();}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(button==Qt::RightButton&&filter_tool_session_&&filter_tool_session_->pen_type>=2){
        try{back_filter_tool_point();}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(button==Qt::RightButton&&document_handoff_ready()){
        if(PreferenceSettings().value("PrefInfo/UseContextMenu",0).toInt()){if(context_menu_requested)context_menu_requested(mapToGlobal(point.toPoint()));}
        else if(document){spuit_session_=SpuitSession{document,tool,false};++spuit_serial_;sample_spuit(document_point(point),modifiers);}
        return;
    }
    if(button!=Qt::LeftButton)return;
    if(tool=="TRNS")return;
    if(tool=="FRMV"||tool=="VPMV"){if(geometry_tool_requested)geometry_tool_requested();return;}
    if(tool=="BFIL"){
        const QPointer<Canvas> alive(this);const auto report=error;
        try{if(document&&consecutive_fill_point){if(!native_tool_view_supported())throw std::invalid_argument("连续填充需要整数滚动的原生画布视图");const auto p=document_point(discrete_view_point(point));const auto x=retas::legacy_rt_double_to_int(p.x()),y=retas::legacy_rt_double_to_int(p.y());if(!x||!y)throw std::invalid_argument("连续填充坐标超出范围");const auto c=options.color;const auto packed=std::uint64_t(c.r)|(std::uint64_t(c.g)<<16)|(std::uint64_t(c.b)<<32)|(std::uint64_t(c.a)<<48);consecutive_fill_point({double(*x),double(*y)},packed);}}
        catch(const std::exception& e){report_if_alive(alive,report,QString::fromUtf8(e.what()));}return;
    }
    const bool stylos_alt=(modifiers&Qt::AltModifier)&&document&&retas::stylos_filter_detail::is_drawing(document->data);
    const bool drawing_primitive=stylos_alt&&(tool=="LINE"||tool=="CURV"||tool=="SHAP");
    if((modifiers&Qt::AltModifier)&&!drawing_primitive&&(tool=="LINE"||tool=="CURV"||tool=="SHAP"||tool=="GRAD")){
        if(document){spuit_session_=SpuitSession{document,tool,true};++spuit_serial_;sample_spuit(document_point(point),modifiers);}return;
    }
    bool drawing_eraser=false;
    if(tool=="ERAS"&&document&&document->data.active_plane()){
        const auto& layer=document->data.layers[document->data.current_layer];
        if(layer.family==0x22100000||layer.family==0x24400000){
            const auto* current=document->data.active_plane();
            drawing_eraser=!current->raster||(current->common.opacity_mode!=4&&
                std::ranges::any_of(layer.planes,[](const auto& p){
                    return !p.raster&&p.common.flags[2]&&p.common.flags[1]&&p.common.flags[0]!=1;
                }));
        }
    }
    if(drawing_eraser||tool=="LPUS"||tool=="PEN "||tool=="ABEF"||tool=="LINE"||tool=="CURV"||tool=="SHAP"||tool=="PLLN"||tool=="GRAD"||tool=="STMP"){
        const QPointer<Canvas> alive(this);const auto report=error;try{begin_extended(point,pressure,modifiers);}catch(const std::exception& e){if(alive){cancel_extended();if(report)report(QString::fromUtf8(e.what()));}}return;
    }
    if(tool=="TEXT"||tool=="LTMV"){
        const QPointer<Canvas> alive(this);const auto report=error;
        try{if(tool=="TEXT")begin_text(point,modifiers);else begin_light_move(point);}
        catch(const std::exception& e){if(alive){cancel_gesture();if(alive&&report)report(QString::fromUtf8(e.what()));}}
        return;
    }
    auto pos=document_point(point);
    if(tool=="ZOOM"){
        zooming_=true;zoom_start_=zoom_current_=discrete_view_point(point);zoom_preview_.reset();
        zoom_direction_in_=zoom_options_.mode^bool(modifiers&Qt::AltModifier);
        if(!zoom_direction_in_)step_native_zoom_at(false,zoom_start_);
        return;
    }
    // Only providers with a native538C90 wrapper borrow Spuit. Other Alt
    // meanings (for example ZOOM direction) keep their own route.
    const bool borrow_spuit=tool==this->tool&&!(stylos_alt&&tool=="JINT")&&(modifiers&Qt::AltModifier)&&(tool=="BKT "||tool=="PNCL"
        ||tool=="BRSH"||tool=="ABRS"||tool=="LINE"||tool=="CURV"||tool=="SHAP"
        ||tool=="JINT"||tool=="LCOL"||tool=="CLFL"||tool=="GRAD"||tool=="SPFL");
    if(tool=="SPUI"||borrow_spuit){
        if(!document)return;
        spuit_session_=SpuitSession{document,tool,borrow_spuit};++spuit_serial_;
        sample_spuit(pos,modifiers);
        return;
    }
    if(tool=="LYMV"){
        try{begin_layer_move(point,false);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(tool=="SLRC"&&!lasso_session_){
        try{begin_rect(point,modifiers);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(tool=="SLOB"){
        try{begin_guide_edit(point);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(tool=="SLTR"&&!lasso_session_){
        try{begin_trace(point,pressure,modifiers);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(tool=="SLWD"){
        try{begin_wand(point,modifiers);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(tool=="SLLA"||lasso_session_){
        try{begin_lasso(point,modifiers);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(document->data.has_unrendered_content()&&tool!="SLRC"){
        if(error)error("当前文件包含尚未接入渲染的平面，已保留数据；编辑暂不可用。");return;
    }
    if(drawing_){
        if(filter_tool_session_&&filter_tool_session_->pen_type>=2){
            try{continue_filter_tool(pos,modifiers);}
            catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        }
        return;
    }
    if(!settle_other_views())return;
    if(tool!="SLRC")try{if(!settle_floating_content())return;}
    catch(const std::exception& e){if(error)error(QString::fromUtf8(e.what()));return;}
    auto* plane=document->data.active_plane();
    const bool native_stroke=tool=="PNCL"||tool=="BRSH"||tool=="ABRS"||tool=="ERAS";
    const bool native_fill=tool=="BKT "||tool=="CLFL"||tool=="SPFL";
    const bool native_range=tool=="JINT"||tool=="LSMT"||tool=="LVOL"||tool=="BLUR"||tool=="DUST"||tool=="LCOL";
    const bool vector_bucket=tool=="BKT "&&plane&&!plane->opaque&&!plane->raster&&(plane->family==0x22100001||plane->family==0x22100002);
    const bool vector_close=(tool=="CLFL"||tool=="SPFL")&&plane&&!plane->opaque&&!plane->raster&&(plane->family==0x22100001||plane->family==0x22100002);
    const bool vector_line_edit=(tool=="LSMT"||(plane&&!plane->raster&&(tool=="JINT"||tool=="LVOL")))&&filter_tool_target_supported(tool);
    if(tool!="SLRC"&&!vector_bucket&&!vector_close&&!vector_line_edit&&(!plane||!plane->raster||((native_stroke||native_fill||native_range)?!retas::raster_stroke_surface_supported(*plane->raster):!plane->raster->can_edit()))){if(error)error("请选择可编辑的光栅平面。");return;}
    try{pos=begin_snap(point);}
    catch(const std::exception& e){gesture_snap_={};if(error)error(QString::fromUtf8(e.what()));return;}
    ++fill_session_serial_;start_=previous_=pos;
    if(tool=="BRSH"||tool=="ABRS"||tool=="PNCL"||tool=="ERAS"){
        try{begin_raster_stroke(pos,pressure,modifiers);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if((tool=="LCOL"||tool=="JINT"||tool=="LSMT"||tool=="LVOL"||tool=="BLUR"||tool=="DUST"||tool=="CLFL")){
        try{
            begin_filter_tool(pos,pressure,modifiers,tool);
            if(vector_line_edit&&filter_tool_session_->pen_type==1
               &&(selection_view_degrees_||selection_view_mirror_x_||selection_view_mirror_y_)){
                auto& session=*filter_tool_session_;
                session.rotated_rectangle=true;
                session.anchor=session.tip=point;
            }
        }
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(tool=="SPFL"){
        try{
            bool continuing=spread_fill_pending_&&fill_target_matches();
            if(spread_fill_pending_&&!continuing){
                QPointer<Canvas> alive(this);flush_spread_fill();if(!alive)return;
                plane=document->data.active_plane();
                if(!plane||plane->opaque||(plane->raster?!retas::raster_stroke_surface_supported(*plane->raster):(plane->family!=0x22100001&&plane->family!=0x22100002)))return;
            }
            const auto layer_index=document->data.current_layer;
            auto& layer=document->data.layers.at(std::size_t(layer_index));
            const auto plane_index=layer.current_plane;
            auto& target=layer.planes.at(std::size_t(plane_index));
            const auto checked_origin=fill_origin(layer,target);
            if(!checked_origin)throw std::invalid_argument("填充目标的坐标超出可显示范围。");
            const auto origin=*checked_origin;
            const auto local=pos-QPointF(origin);
            if(!std::isfinite(local.x())||!std::isfinite(local.y())||local.x()<0||local.y()<0
                ||local.x()>=(target.raster?target.raster->width:layer.common.width)||local.y()>=(target.raster?target.raster->height:layer.common.height)){
                return;
            }
            const auto face=target.raster?std::optional<int>{}:retas::capture_vector_spread_fill_face(document->data,{local.x(),local.y()});
            const auto sample=target.raster?retas::raster_stroke_surface_pixel(*target.raster,int(std::floor(local.x())),int(std::floor(local.y()))):retas::Pixel{};
            if(target.raster?!sample.a:!face)return;
            (void)undo_delay_ms(fill_settings.undo_time_seconds);
            if(continuing)spread_fill_timer_->stop();
            else{
                fill_layer_index_=layer_index;fill_plane_index_=plane_index;fill_plane_origin_=origin;
                fill_target_size_=QSize(target.raster?target.raster->width:layer.common.width,target.raster?target.raster->height:layer.common.height);
                fill_document_=document;fill_generation_=document->state_generation();fill_selection_.reset();
                before_=GestureBaseline{document,document->state_generation(),document->data,document->region_selection_generation()};gesture_damage_={};spread_fill_changed_=false;
            }
            fill_resolution_=target.raster?target.raster->resolution:layer.common.resolution;fill_use_mm_=fill_settings.use_mm_for_tools!=0;
            spread_fill_session_=fill_settings.spread_fill;spread_fill_sample_=sample;spread_fill_face_=face;
            fill_region_selection_=document->region_selection;fill_selection_generation_=document->region_selection_generation();
            fill_selection_=fill_region_selection_.state==retas::SelectionLayerState::FullPlane
                ?std::optional<retas::RasterSelection>{}:target.raster?retas::raster_selection(*document,layer,*target.raster,retas::RasterSelectionSource::BackingSurface):
                owner_selection(fill_region_selection_,{origin.x(),origin.y()},layer.common.width,layer.common.height);
            start_=previous_=pos;previous_pressure_=pressure;drawing_=true;spread_fill_active_=true;
        }catch(const std::exception& exception){
            QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();
            report_if_alive(alive,report,QString::fromUtf8(exception.what()));
        }
        return;
    }
    if(tool=="BKT "){
        auto* target=document->data.active_plane();
        if(target&&is_line_plane(target->family)){
            if(error)error("请在彩色或普通光栅平面上使用填充工具。");
            return;
        }
        auto settings=fill_settings;
        if(modifiers&Qt::ShiftModifier)settings.active_bucket().include.mode=retas::IncludeFillMode::None;
        auto before=document->data;
        retas::FillResult result;
        int offset_x{},offset_y{};
        try{
            const auto layer_index=document->data.current_layer;
            if(layer_index<0||layer_index>=int(document->data.layers.size())){
                if(error)error("请选择可编辑的光栅平面。");return;
            }
            const auto& layer=document->data.layers[layer_index];
            const auto plane_index=layer.current_plane;
            if(plane_index<0||plane_index>=int(layer.planes.size())){
                if(error)error("请选择可编辑的光栅平面。");return;
            }
            const auto& plane=layer.planes[plane_index];
            const auto origin=fill_origin(layer,plane);
            if(!origin)throw std::invalid_argument("填充目标的坐标超出支持范围。");
            offset_x=origin->x();offset_y=origin->y();
            const auto references=fill_references?fill_references():retas::FillReferences{};
            if(vector_bucket)result=retas::fill_vector_document(document->data,{pos.x()-offset_x,pos.y()-offset_y},options.color,settings,document->region_selection,{},references);
            else{const auto local_selection=retas::raster_selection(*document,layer,*plane.raster);
                result=retas::fill_document(document->data,{pos.x()-offset_x,pos.y()-offset_y},options.color,settings,local_selection,{},references);}
            if(!result.handled){
                document->data=std::move(before);
                if(error)error(QString::fromStdString(result.error.empty()?"当前平面不支持填充。":result.error));
                return;
            }
            if(result.cancelled){document->data=std::move(before);return;}
            if(!result.changed&&!result.storage_changed&&!result.performed)return;
            document->commit(std::move(before),"填充",retas::HistorySelection::PreserveCurrent);
        }catch(const std::exception& e){
            document->data=std::move(before);
            if(error)error(QString::fromUtf8(e.what()));
            return;
        }
        const QRect damage(result.dirty.x+offset_x,result.dirty.y+offset_y,result.dirty.width,result.dirty.height);
        QPointer<Canvas> alive(this);
        const auto notify=pixels_changed;const auto notify_changed=changed;const auto report=error;
        try{refresh_region(damage);}catch(const std::exception& e){
            report_if_alive(alive,report,QString::fromUtf8(e.what()));
        }
        if(!alive)return;
        if(notify)try{notify(damage);}catch(const std::exception& e){
            report_if_alive(alive,report,QString::fromUtf8(e.what()));
        }
        if(!alive)return;
        if(notify_changed)try{notify_changed();}catch(const std::exception& e){
            report_if_alive(alive,report,QString::fromUtf8(e.what()));
        }
        return;
    }
    before_=GestureBaseline{document,document->state_generation(),document->data,document->region_selection_generation()};drawing_=true;gesture_damage_={};raster_gesture_changed_=false;
    if(tool=="SLRC"){rectangle_selection_preview_=retas::Rect{int(pos.x()),int(pos.y()),0,0};update();return;}
    try{if(tool!="LINE"&&tool!="SHAP")paint_at(pos,pos,pressure);}
    catch(const std::exception& e){
        QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();
        report_if_alive(alive,report,QString::fromUtf8(e.what()));
    }
}
QPointF Canvas::drag_pan(QPointF point) const{
    auto next=pan_before_+discrete_view_point(point)-pan_start_;
    if(pan_projection_){
        auto projected=*pan_projection_;const auto area=drawable_rect();projected.resize({area.width(),area.height()});if(projected.zoom_units()!=int(zoom_*4096))projected.set_zoom(int(zoom_*4096));
        projected.drag_from(pan_projection_->scroll(),retas::truncate_view_point(pan_start_.x(),pan_start_.y()),retas::truncate_view_point(point.x(),point.y()));
        const auto origin=projected.origin();next=QPointF(origin.x+area.x(),origin.y+area.y())-viewport_origin(zoom_);
    }
    return next;
}
void Canvas::finish_pan(QPointF point){
    const auto next=drag_pan(point);const bool moved=next!=pan_;
    pan_=next;panning_=false;pan_button_=Qt::NoButton;pan_projection_.reset();
    if(moved){const QPointer<Canvas> alive(this);const auto notify=changed;const auto report=error;update();
        if(notify)try{notify();}catch(const std::exception& e){report_if_alive(alive,report,QString::fromUtf8(e.what()));}}
}
void Canvas::move(QPointF point,qreal pressure,Qt::KeyboardModifiers modifiers){
    position_drawing_cursor(discrete_view_point(point).toPoint(),modifiers);
    if(extended_gesture_){const auto held=extended_gesture_;const QPointer<Canvas> alive(this);const auto report=error;try{move_extended(point,pressure,modifiers);}catch(const std::exception& e){if(alive){if(extended_gesture_==held)cancel_extended();if(report)report(QString::fromUtf8(e.what()));}}return;}
    if(text_session_||light_move_session_){
        const QPointer<Canvas> alive(this);const auto report=error;
        try{if(text_session_)move_text(point,modifiers);else move_light_move(point,modifiers);}
        catch(const std::exception& e){if(alive){cancel_gesture();if(alive&&report)report(QString::fromUtf8(e.what()));}}return;
    }

    if(guide_edit_session_){
        try{move_guide_edit(point);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(guide_create_session_){
        try{move_guide_create(point);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(panning_){
        const auto next=drag_pan(point);
        if(next!=pan_){pan_=next;update();if(changed)changed();}
        return;
    }
    if(zooming_){
        zoom_current_=discrete_view_point(point);
        if(zoom_direction_in_&&zoom_options_.drag){
            const auto previous_preview=zoom_preview_;
            zoom_preview_=QRectF(zoom_start_,zoom_current_).normalized();
            QRect damage=zoom_preview_->toAlignedRect().adjusted(-2,-2,2,2);
            if(previous_preview)damage=damage.united(previous_preview->toAlignedRect().adjusted(-2,-2,2,2));
            update(damage);
        }
        return;
    }
    if(spuit_session_){sample_spuit(document_point(point),modifiers);return;}
    if(layer_move_session_){
        if(!layer_move_session_->keyboard)try{move_layers(retas::truncate_view_point(point.x(),point.y()),modifiers&Qt::ShiftModifier);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(rect_session_){
        try{move_rect(point,modifiers);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(lasso_session_){
        try{move_lasso(point,modifiers);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(trace_session_){
        try{move_trace(point,pressure);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(!drawing_)return;
    auto pos=document_point(point);
    if(filter_tool_session_||(tool=="LCOL"||tool=="JINT"||tool=="LSMT"||tool=="LVOL"||tool=="BLUR"||tool=="DUST"||tool=="CLFL")){
        try{
            if(!filter_tool_target_matches())throw std::runtime_error("范围工具的目标、选区或视图已改变，手势已取消。");
            if(filter_tool_session_->pen_type==1){
                if(!std::isfinite(pos.x())||!std::isfinite(pos.y()))throw std::invalid_argument("范围输入坐标无效。");
                filter_tool_session_->tip=filter_tool_session_->rotated_rectangle?point:QPointF(std::floor(pos.x()),std::floor(pos.y()));update();
            }else if(filter_tool_session_->pen_type==2){filter_tool_session_->tip=filter_tool_polygon_point(pos,modifiers);update();}
            else if(filter_tool_session_->pen_type==3)append_filter_tool_point(pos,modifiers);
            else if(filter_tool_session_->stylos_brush||pos!=previous_)add_filter_tool_segment(previous_,pos,previous_pressure_,pressure);
            previous_=pos;previous_pressure_=pressure;
        }catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(tool=="SPFL"){
        try{
            const auto anchor=spread_fill_session_.drag_closed_area?start_:previous_;
            if(pos!=anchor&&!apply_spread_fill_segment(anchor,pos))return;
            previous_=pos;previous_pressure_=pressure;
        }catch(const std::exception& exception){
            QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();
            report_if_alive(alive,report,QString::fromUtf8(exception.what()));
        }
        return;
    }
    try{pos=gesture_snap_point(point,modifiers);}
    catch(const std::exception& e){
        const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();
        report_if_alive(alive,report,QString::fromUtf8(e.what()));return;
    }
    if(raster_stroke_session_){
        try{move_raster_stroke(pos,pressure);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(tool=="SLRC"){
        auto bounds=QRectF(start_,pos).normalized();
        rectangle_selection_preview_=retas::Rect{int(bounds.x()),int(bounds.y()),int(bounds.width()),int(bounds.height())};
    }else if(tool!="LINE"&&tool!="SHAP"){
        try{if(!paint_at(previous_,pos,pressure))return;}
        catch(const std::exception& e){
            QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();
            report_if_alive(alive,report,QString::fromUtf8(e.what()));return;
        }
    }
    previous_=pos;if(tool=="SLRC"||tool=="LINE"||tool=="SHAP")update();
}
void Canvas::finish(QPointF point,qreal pressure,Qt::KeyboardModifiers modifiers){
    position_drawing_cursor(discrete_view_point(point).toPoint(),modifiers);
    if(extended_gesture_){const auto held=extended_gesture_;const QPointer<Canvas> alive(this);const auto report=error;try{finish_extended(point,pressure,modifiers);}catch(const std::exception& e){if(alive){if(extended_gesture_==held)cancel_extended();if(report)report(QString::fromUtf8(e.what()));}}return;}
    if(text_session_||light_move_session_){
        const QPointer<Canvas> alive(this);const auto report=error;
        try{if(text_session_)finish_text(point,modifiers);else finish_light_move();}
        catch(const std::exception& e){if(alive){cancel_gesture();if(alive&&report)report(QString::fromUtf8(e.what()));}}return;
    }
    if(tool=="TEXT"||tool=="LTMV")return;
    if(guide_edit_session_){
        const QPointer<Canvas> alive(this);const auto serial=fill_session_serial_;const auto owner=guide_edit_session_->owner;const auto report=error;
        const auto owns=[&]{return alive&&fill_session_serial_==serial&&guide_edit_session_&&guide_edit_session_->owner==owner;};
        // Native's common pointer pump emits a fresh final move before its
        // release callback. Qt release may be the only event with this point.
        try{move_guide_edit(point);if(owns())finish_guide_edit(point);}
        catch(const std::exception& e){if(owns()){cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}}
        return;
    }
    if(guide_create_session_){
        try{finish_guide_create(point);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(layer_move_session_){
        if(layer_move_session_->keyboard)return;
        const QPointer<Canvas> alive(this);const auto serial=fill_session_serial_;const auto owner=before_->owner;const auto report=error;
        const auto owns=[&]{return alive&&fill_session_serial_==serial&&layer_move_session_&&before_&&before_->owner==owner;};
        try{move_layers(retas::truncate_view_point(point.x(),point.y()),modifiers&Qt::ShiftModifier);if(owns())finish_layer_move();}
        catch(const std::exception& e){if(owns()){cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}}
        return;
    }
    if(rect_session_){
        try{finish_rect(point,modifiers);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(spuit_session_){end_spuit();return;}
    if(raster_stroke_session_){
        // Process the primary release even while a middle-button pan is held.
        // A changed viewport is rejected by the captured stroke target guard.
        try{finish_raster_stroke(gesture_snap_point(point,modifiers),pressure);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(panning_){
        finish_pan(point);return;
    }
    if(zooming_){
        QPointer<Canvas> alive(this);
        const auto previous_preview=zoom_preview_;
        zoom_current_=discrete_view_point(point);
        if(zoom_direction_in_){
            const QRectF frame(zoom_start_,zoom_current_);
            const auto normalized=frame.normalized();
            if(zoom_options_.drag&&normalized.width()>0&&normalized.height()>0){
                const auto center=QPointF(
                    qreal((std::int64_t(normalized.left())+std::int64_t(normalized.right()))/2),
                    qreal((std::int64_t(normalized.top())+std::int64_t(normalized.bottom()))/2));
                const auto area=drawable_rect();
                double target=zoom_*std::min(area.width()/normalized.width(),area.height()/normalized.height());
                if(zoom_options_.snap){
                    //468D99 stores the percentage as binary64 before strict
                    //table comparison; a tie retains the earlier/lower entry.
                    const double percent=target*100.0;
                    target=*std::min_element(native_zoom_scales.begin(),native_zoom_scales.end(),[percent](double left,double right){
                        return std::abs(left*100.0-percent)<std::abs(right*100.0-percent);
                    });
                }
                zooming_=false;zoom_direction_in_=true;zoom_start_={};zoom_current_={};zoom_preview_.reset();
                if(previous_preview)update(previous_preview->toAlignedRect().adjusted(-2,-2,2,2));
                set_native_zoom_at(target,center);return;
            }else{
                const auto anchor=zoom_current_;zooming_=false;zoom_direction_in_=true;zoom_start_={};zoom_current_={};zoom_preview_.reset();
                if(previous_preview)update(previous_preview->toAlignedRect().adjusted(-2,-2,2,2));
                step_native_zoom_at(true,anchor);return;
            }
            if(!alive)return;
        }
        zooming_=false;zoom_direction_in_=true;zoom_start_={};zoom_current_={};zoom_preview_.reset();
        if(previous_preview)update(previous_preview->toAlignedRect().adjusted(-2,-2,2,2));
        return;
    }
    if(lasso_session_){
        try{finish_lasso(point,modifiers);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(trace_session_){
        try{finish_trace(point,pressure);}
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(!drawing_)return;
    auto pos=document_point(point);
    if(filter_tool_session_||(tool=="LCOL"||tool=="JINT"||tool=="LSMT"||tool=="LVOL"||tool=="BLUR"||tool=="DUST"||tool=="CLFL")){
        try{
            if(filter_tool_session_&&filter_tool_session_->rotated_rectangle)filter_tool_session_->tip=point;
            finish_filter_tool(pos,pressure,modifiers);
        }
        catch(const std::exception& e){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        return;
    }
    if(tool=="SPFL"){
        try{finish_spread_fill(pos);}
        catch(const std::exception& exception){
            QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();
            report_if_alive(alive,report,QString::fromUtf8(exception.what()));
        }
        return;
    }
    try{
        pos=gesture_snap_point(point,modifiers);
        if(tool=="SLRC"){
            const auto bounds=QRectF(start_,pos).normalized();
            rectangle_selection_preview_=retas::Rect{int(bounds.x()),int(bounds.y()),int(bounds.width()),int(bounds.height())};
        }
        if(tool=="LINE"&&!paint_at(start_,pos,pressure))return;
        if(tool=="SHAP"){
            auto box=QRectF(start_,pos).normalized();
            if(!paint_at(box.topLeft(),box.topRight(),pressure))return;
            if(!paint_at(box.topRight(),box.bottomRight(),pressure))return;
            if(!paint_at(box.bottomRight(),box.bottomLeft(),pressure))return;
            if(!paint_at(box.bottomLeft(),box.topLeft(),pressure))return;
        }
        if(tool!="SLRC"&&tool!="LINE"&&tool!="SHAP"&&pos!=previous_&&!paint_at(previous_,pos,pressure))return;
        if(!baseline_current()||before_->owner!=document)throw std::runtime_error("绘制期间文档已改变，已保留新的修改。");
        if(tool!="SLRC"&&before_->selection_generation!=document->region_selection_generation())
            throw std::runtime_error("绘制期间选区已改变，已终止旧手势并保留新的选区。");
        if(tool=="SLRC"){
            if(before_->selection_generation!=document->region_selection_generation())throw std::runtime_error("选择期间选区已改变，已保留新的选区。");
            const auto r=*rectangle_selection_preview_;
            const auto width=document->data.base.width(),height=document->data.base.height();
            const auto left=std::clamp<std::int64_t>(r.x,0,width);
            const auto top=std::clamp<std::int64_t>(r.y,0,height);
            const auto right=std::clamp<std::int64_t>(std::int64_t(r.x)+r.width,left,width);
            const auto bottom=std::clamp<std::int64_t>(std::int64_t(r.y)+r.height,top,height);
            auto selected=document->region_selection;
            if(right>left&&bottom>top){
                const auto x=left-selected.origin[0],y=top-selected.origin[1];
                if(x<std::numeric_limits<int>::min()||x>std::numeric_limits<int>::max()
                    ||y<std::numeric_limits<int>::min()||y>std::numeric_limits<int>::max())throw std::invalid_argument("选区原点超出支持范围。");
                selected=retas::rectangle_selection({int(x),int(y),int(right-left),int(bottom-top)},selected.origin,
                    retas::selection_carrier_size(selected,width,height));
            }
            // sub_567800 admits history even when page clipping is empty;
            // sub_615830 preserves the selection owner's point on replacement.
            document->select_region(std::move(selected),"矩形选择");
        }else if(raster_gesture_changed_)document->commit(std::move(before_->data),"绘制",retas::HistorySelection::PreserveCurrent);
        const bool notify_content=tool=="SLRC"||raster_gesture_changed_;
        before_.reset();drawing_=false;gesture_snap_={};rectangle_selection_preview_.reset();
        if(tool=="SLRC")redraw_selection_views(document);
        if(tool=="SLRC"||tool=="LINE"||tool=="SHAP")update();
        const auto damage=gesture_damage_;
        QPointer<Canvas> alive(this);const auto notify=pixels_changed;
        const auto notify_changed=changed;const auto report=error;
        if(tool!="SLRC"&&!damage.isEmpty()&&notify)try{notify(damage);}catch(const std::exception& e){
            report_if_alive(alive,report,QString::fromUtf8(e.what()));
        }
        if(!alive)return;
        if(notify_content&&notify_changed)try{notify_changed();}catch(const std::exception& e){
            report_if_alive(alive,report,QString::fromUtf8(e.what()));
        }
    }catch(const std::exception& e){
        QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();
        report_if_alive(alive,report,QString::fromUtf8(e.what()));
    }
}
void Canvas::cancel_gesture(){cancel_gesture_impl(nullptr);}
bool Canvas::baseline_current() const{
    return before_&&before_->owner&&before_->owner->state_generation()==before_->generation;
}
bool Canvas::settle_for_edit(){
    const QPointer<Canvas> alive(this);const auto owner=document;
    if(!owner)return false;
    const bool stale_baseline=(trace_session_&&!trace_target_matches())||(before_&&(!baseline_current()||before_->owner!=owner))
        ||(guide_create_session_&&!guide_create_target_matches())||(guide_edit_session_&&!guide_edit_target_matches());
    auto expected_generation=owner->state_generation();
    cancel_gesture_impl(&expected_generation);
    return alive&&!stale_baseline&&document==owner&&owner->state_generation()==expected_generation&&document_handoff_ready();
}
void Canvas::cancel_gesture_impl(std::uint64_t* settled_generation){
    end_pen_history_group();
    const QPointer<Canvas> live(this);
    const auto entry_serial=fill_session_serial_;
    cancel_extended();
    if(!live||extended_gesture_||entry_serial!=fill_session_serial_)return;
    refresh_preference_cursor();
    if(const auto text_owner=text_gesture_document()){
        const QPointer<Canvas> alive(this);const auto report=error;cancel_text();
        if(!alive)return;
        panning_=false;pan_button_=Qt::NoButton;pan_projection_.reset();tablet_active_=false;last_tablet_pressure_=1;++fill_session_serial_;
        if(QWidget::mouseGrabber()==this)releaseMouse();if(!alive)return;
        // End the old session before refresh notifications can start another.
        try{refresh_content_views(text_owner);}catch(const std::exception& e){if(alive&&report)report(QString::fromUtf8(e.what()));}
        return;
    }
    light_move_session_.reset();
    panning_=false;pan_button_=Qt::NoButton;pan_projection_.reset();
    if(wand_nudge_session_){const QPointer<Canvas> alive(this);finish_wand_nudge();if(!alive)return;}
    if(rect_session_){rect_session_.reset();drawing_=false;panning_=false;zooming_=false;tablet_active_=false;last_tablet_pressure_=1;gesture_snap_={};++fill_session_serial_;
        const QPointer<Canvas> alive(this);if(QWidget::mouseGrabber()==this)releaseMouse();if(alive)update();return;}
    if(trace_session_){cancel_trace();return;}
    if(raster_stroke_session_){cancel_raster_stroke();return;}
    end_spuit();
    if(spread_fill_pending_&&!drawing_){
        QPointer<Canvas> alive(this);flush_spread_fill(settled_generation);if(!alive)return;
        tablet_active_=false;last_tablet_pressure_=1;return;
    }
    if(spread_fill_timer_)spread_fill_timer_->stop();
    const auto owner=guide_edit_session_?guide_edit_session_->owner:guide_create_session_?guide_create_session_->owner:before_?before_->owner:document;
    const bool stale_edit=guide_edit_session_&&!guide_edit_owned();
    const bool restoring_edit=rollback_guide_edit();
    const bool creating_guide=guide_create_session_.has_value();
    const bool stale_creation=creating_guide&&!guide_create_owned();
    const bool restoring_creation=rollback_guide_create();
    const bool restoring_guide=guide_move_owned();
    const bool guide_session=layer_move_session_&&layer_move_session_->guide_before.has_value();
    const bool restoring=restoring_edit||restoring_creation||restoring_guide||(!guide_session&&baseline_current());
    const bool restoring_grid=restoring&&layer_move_session_&&layer_move_session_->grid_before.has_value();
    const bool restoring_overlay=restoring_edit||restoring_grid||restoring_guide||restoring_creation;
    const bool stale_target=stale_edit||stale_creation||(before_.has_value()&&!restoring);
    const auto zoom_preview=zoom_preview_;
    const auto notify=pixels_changed;const auto notify_changed=changed;const auto report=error;
    QPointer<Canvas> alive(this);
    if(restoring_grid){
        owner->grid.origin=layer_move_session_->grid_before->origin;owner->grid.position=layer_move_session_->grid_before->position;
    }else if(restoring_guide)rollback_guide_move();
    else if(restoring&&!restoring_creation&&!restoring_edit)owner->data=std::move(before_->data);
    if(restoring&&layer_move_session_&&layer_move_session_->attached_before&&owner->attached_temporary_generation()==layer_move_session_->attached_generation)
        owner->publish_attached_temporary_layers(*layer_move_session_->attached_before);
    // Releasing a shared selection move preserves its begin-time history and
    // last valid position. It is not a polygon-preview cancellation.
    end_lasso_move();
    detach_filter_temporary();
    const QRect stamp_damage=filter_tool_session_?filter_tool_session_->stamp_damage:QRect{};
    rectangle_selection_preview_.reset();before_.reset();lasso_session_.reset();filter_tool_session_.reset();layer_move_session_.reset();guide_create_session_.reset();guide_edit_session_.reset();gesture_snap_={};drawing_=false;panning_=false;zooming_=false;zoom_direction_in_=true;tablet_active_=false;
    spread_fill_pending_=false;spread_fill_changed_=false;reset_fill_session();
    last_tablet_pressure_=1;zoom_start_={};zoom_current_={};zoom_preview_.reset();
    if(QWidget::mouseGrabber()==this)releaseMouse();
    if(!stamp_damage.isEmpty()&&document==owner){
        try{refresh_region(stamp_damage);}catch(const std::exception& e){report_if_alive(alive,report,QString::fromUtf8(e.what()));}
        if(!alive)return;
    }
    if(restoring_overlay)redraw_overlays(owner);
    if(!alive)return;
    if(zoom_preview)update(zoom_preview->toAlignedRect().adjusted(-2,-2,2,2));else update();
    if(restoring&&document==owner&&(restoring_overlay||!gesture_damage_.isEmpty())){
        try{if(!restoring_overlay)refresh_region(gesture_damage_);update();}catch(const std::exception& e){
            report_if_alive(alive,report,QString::fromUtf8(e.what()));
        }
        if(!alive)return;
        if(notify)try{notify(gesture_damage_);}catch(const std::exception& e){
            report_if_alive(alive,report,QString::fromUtf8(e.what()));
        }
        if(!alive)return;
        if(notify_changed)try{notify_changed();}catch(const std::exception& e){
            report_if_alive(alive,report,QString::fromUtf8(e.what()));
        }
    }
    if(alive&&stale_target)report_if_alive(alive,report,"手势期间编辑目标已改变；已终止旧目标事务且未覆盖新状态。");
}
void Canvas::refresh_preference_cursor(bool drawing){
    PreferenceSettings settings;
    drawing_cursor_.enabled=settings.value("PrefInfo/RealCursorSize",0).toBool();
    drawing_cursor_.hide_on_draw=settings.value("PrefInfo/HideCursorOnDraw",0).toBool();
    if(drawing_cursor_.enabled)drawing_cursor_.metric=settings.value("PrefInfo/UseMmForTool",0).toBool();
    if(drawing_cursor_.enabled&&tool=="PEN "&&!extended_gesture_){
        const auto pen=current_stylos_pen_settings();drawing_cursor_.pen_mm=pen.width_mm;drawing_cursor_.pen_px=pen.width_px;
    }
    update_drawing_cursor();
    if(drawing&&(drawing_||raster_stroke_session_||trace_session_||extended_gesture_)&&drawing_cursor_.hide_on_draw){setCursor(Qt::BlankCursor);return;}
    if(drawing_cursor_.enabled&&document&&(tool=="BRSH"||tool=="ABRS")){
        const bool metric=settings.value("PrefInfo/UseMmForTool",0).toInt()!=0;
        const double width=tool=="ABRS"?(metric?airbrush_tool_settings.width_mm*document->data.base.dpi/25.4:airbrush_tool_settings.width_px):(metric?brush_tool_settings.width_mm*document->data.base.dpi/25.4:brush_tool_settings.width_px);
        const auto pixels=width*zoom_;if(!std::isfinite(pixels)){setCursor(Qt::CrossCursor);return;}const int size=int(std::clamp(std::round(pixels),3.0,255.0));QPixmap shape(size+2,size+2);shape.fill(Qt::transparent);QPainter painter(&shape);painter.setPen(QPen(Qt::white,2));painter.drawEllipse(QRect(1,1,size-1,size-1));painter.setPen(QPen(Qt::black,1));painter.drawEllipse(QRect(1,1,size-1,size-1));painter.end();setCursor(QCursor(shape));return;
    }
    setCursor(settings.value("PrefInfo/UseCrossCursor",0).toInt()?Qt::CrossCursor:Qt::ArrowCursor);
}
void Canvas::mousePressEvent(QMouseEvent* e){
    if(tablet_active_&&e->source()!=Qt::MouseEventNotSynthesized){e->accept();return;}
    const QPointer<Canvas> alive(this);begin(e->position(),1,e->button(),e->modifiers());if(alive)refresh_preference_cursor(true);
}
void Canvas::mouseDoubleClickEvent(QMouseEvent* e){
    if(tool=="ABEF"){e->accept();return;} // Enter is the admitted point-list finalizer.

    if(e->button()==Qt::LeftButton&&measure_visible_&&!contains_client(drawable_rect(),e->position())){
        begin(e->position(),1,e->button(),e->modifiers());e->accept();return;
    }
    if(e->button()==Qt::LeftButton&&tool=="SLOB"){
        begin(e->position(),1,e->button(),e->modifiers());e->accept();return;
    }
    if(lasso_session_&&e->button()==Qt::LeftButton){
        try{begin_lasso(e->position(),e->modifiers(),true);}
        catch(const std::exception& error){const QPointer<Canvas> alive(this);const auto report=this->error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(error.what()));}
        e->accept();return;
    }
    if(filter_tool_session_&&filter_tool_session_->pen_type>=2&&e->button()==Qt::LeftButton){
        try{continue_filter_tool(document_point(e->position()),e->modifiers(),true);}
        catch(const std::exception& error){const QPointer<Canvas> alive(this);const auto report=this->error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(error.what()));}
        e->accept();return;
    }
    QWidget::mouseDoubleClickEvent(e);
}
void Canvas::mouseMoveEvent(QMouseEvent* e){
    if(tablet_active_&&e->source()!=Qt::MouseEventNotSynthesized){e->accept();return;}
    move(e->position(),1,e->modifiers());
}
void Canvas::mouseReleaseEvent(QMouseEvent* e){
    refresh_preference_cursor();
    if(e->button()==Qt::RightButton&&spuit_session_){end_spuit();e->accept();return;}
    if(tablet_active_&&e->source()!=Qt::MouseEventNotSynthesized){e->accept();return;}
    if(panning_&&e->button()==pan_button_){finish_pan(e->position());e->accept();return;}
    if(extended_gesture_&&e->button()!=Qt::LeftButton){e->accept();return;}
    if(raster_stroke_session_||tool=="PNCL"||tool=="BRSH"||tool=="ABRS"||tool=="ERAS"){
        if(e->button()==Qt::MiddleButton)panning_=false;
        else if(e->button()==Qt::LeftButton)finish(e->position(),1,e->modifiers());
        e->accept();return;
    }
    if(text_session_||light_move_session_||tool=="TEXT"||tool=="LTMV"){
        if(e->button()==Qt::LeftButton)finish(e->position(),1,e->modifiers());e->accept();return;
    }
    if(guide_create_session_||guide_edit_session_){
        if(e->button()==Qt::LeftButton)finish(e->position(),1,e->modifiers());
        e->accept();return;
    }
    if(layer_move_session_||tool=="LYMV"){
        if(e->button()==Qt::MiddleButton)panning_=false;
        else if(e->button()==Qt::LeftButton&&layer_move_session_)finish(e->position(),1,e->modifiers());
        e->accept();return;
    }
    if(spuit_session_||tool=="SPUI"){
        if(e->button()==Qt::MiddleButton)panning_=false;
        else if(e->button()==Qt::LeftButton)end_spuit();
        e->accept();return;
    }
    if(tool=="SLLA"||lasso_session_){
        if(e->button()==Qt::MiddleButton)panning_=false;
        else if(e->button()==Qt::LeftButton&&lasso_session_)try{finish_lasso(e->position(),e->modifiers());}
        catch(const std::exception& error){const QPointer<Canvas> alive(this);const auto report=this->error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(error.what()));}
        e->accept();return;
    }

    if(tool=="SLTR"||trace_session_){
        if(e->button()==Qt::MiddleButton)panning_=false;
        else if(e->button()==Qt::LeftButton&&trace_session_)finish(e->position(),1,e->modifiers());
        e->accept();return;
    }
    if((tool=="LCOL"||tool=="JINT"||tool=="LSMT"||tool=="LVOL"||tool=="BLUR"||tool=="DUST"||tool=="CLFL")||filter_tool_session_){
        if(e->button()==Qt::MiddleButton)panning_=false;
        else if(e->button()==Qt::LeftButton&&filter_tool_session_){
            // A concurrent middle-button pan must not swallow the primary
            // release. The normal target guard rejects a changed viewport.
            try{
                if(filter_tool_session_->rotated_rectangle)filter_tool_session_->tip=e->position();
                finish_filter_tool(document_point(e->position()),1,e->modifiers());
            }
            catch(const std::exception& error){const QPointer<Canvas> alive(this);const auto report=this->error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(error.what()));}
        }
        e->accept();return;
    }
    finish(e->position(),1,e->modifiers());
}
void Canvas::tabletEvent(QTabletEvent* e){
    tablet_eraser_tip_=e->pointerType()==QPointingDevice::PointerType::Eraser;
    if(PreferenceSettings().value("PrefInfo/UseMouseMode",0).toInt()){
        const QPointer<Canvas> alive(this);tablet_active_=false;
        if(e->type()==QEvent::TabletPress)begin(e->position(),1,Qt::LeftButton,e->modifiers());
        else if(e->type()==QEvent::TabletMove)move(e->position(),1,e->modifiers());
        else if(e->type()==QEvent::TabletRelease)finish(e->position(),1,e->modifiers());
        if(alive)refresh_preference_cursor(e->type()!=QEvent::TabletRelease);e->accept();return;
    }
    if(e->type()!=QEvent::TabletPress)refresh_preference_cursor(e->type()!=QEvent::TabletRelease);
    QPointer<Canvas> alive(this);const auto notify_pressure=pressure_changed;const auto report=error;
    if(notify_pressure)try{notify_pressure(e->pressure());}catch(const std::exception& exception){
        report_if_alive(alive,report,QString::fromUtf8(exception.what()));
    }
    if(!alive){e->accept();return;}
    if(e->type()==QEvent::TabletPress){
        tablet_active_=true;last_tablet_pressure_=e->pressure();begin(e->position(),e->pressure(),Qt::LeftButton,e->modifiers());
        if(!alive){e->accept();return;}
        refresh_preference_cursor(true);
    }
    if(e->type()==QEvent::TabletMove){
        if(e->pressure()>0)last_tablet_pressure_=e->pressure();
        move(e->position(),e->pressure(),e->modifiers());
        if(!alive){e->accept();return;}
    }
    if(e->type()==QEvent::TabletRelease){
        const auto session=extended_gesture_;
        try{drain_stylos_tablet_release(e->position(),e->pressure(),e->modifiers());}
        catch(const std::exception& failure){
            if(alive&&extended_gesture_==session){cancel_extended();report_if_alive(alive,report,QString::fromUtf8(failure.what()));}
            if(alive)tablet_active_=false;
            e->accept();return;
        }
        if(!alive||extended_gesture_!=session){e->accept();return;}
        finish(e->position(),e->pressure()>0?e->pressure():last_tablet_pressure_,e->modifiers());
        if(alive)tablet_active_=false;
    }
    e->accept();
}
void Canvas::wheelEvent(QWheelEvent* e){
    if(!settle_layer_move_view_change()){e->accept();return;}
    if(bool(e->modifiers()&Qt::ControlModifier)!=PreferenceSettings().value("PrefInfo/ZoomOnMouseWheel",false).toBool())set_zoom(zoom_*std::pow(1.0015,e->angleDelta().y()));
    else {pan_+=QPointF(e->angleDelta().x()/2.0,e->angleDelta().y()/2.0);update();if(changed)changed();}e->accept();
}
void Canvas::keyPressEvent(QKeyEvent* e){
    if(extended_gesture_){const QPointer<Canvas> alive(this);const auto report=error;try{if(key_extended(e->key())){e->accept();return;}}catch(const std::exception& failure){if(alive){cancel_extended();if(report)report(QString::fromUtf8(failure.what()));}return;}}
    if(tool=="LTMV"&&e->key()>=Qt::Key_Left&&e->key()<=Qt::Key_Down){
        const int step=1;const QPointer<Canvas> alive(this);const auto report=error;
        try{nudge_light_move(e->key()==Qt::Key_Left?-step:e->key()==Qt::Key_Right?step:0,e->key()==Qt::Key_Up?-step:e->key()==Qt::Key_Down?step:0);}
        catch(const std::exception& failure){if(alive&&report)report(QString::fromUtf8(failure.what()));}e->accept();return;
    }
    if(e->key()==Qt::Key_Space&&PreferenceSettings().value("PrefInfo/SpacekeyUsedHandtool",false).toBool()&&document_handoff_ready()){
        space_hand_down_=true;e->accept();return;
    }
    if(guide_create_session_||guide_edit_session_){
        if(e->key()==Qt::Key_Escape)cancel_gesture();e->accept();return;
    }
    if((tool=="SLWD"||tool=="SLTR"||tool=="SLRC"||tool=="SLLA")&&!drawing_&&!lasso_session_&&e->key()>=Qt::Key_Left&&e->key()<=Qt::Key_Down&&!(e->modifiers()&~Qt::ShiftModifier)){
        const int step=e->modifiers()&Qt::ShiftModifier?10:1;
        try{nudge_wand(e->key()==Qt::Key_Left?-step:e->key()==Qt::Key_Right?step:0,
            e->key()==Qt::Key_Up?-step:e->key()==Qt::Key_Down?step:0);}
        catch(const std::exception& exception){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(exception.what()));}
        e->accept();return;
    }
    if(tool=="LYMV"&&e->key()>=Qt::Key_Left&&e->key()<=Qt::Key_Down&&!(e->modifiers()&~Qt::ShiftModifier)){
        try{nudge_layers(e);}
        catch(const std::exception& exception){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(exception.what()));}
        e->accept();return;
    }
    if(lasso_session_){
        // The original synchronous held-button pump drops keyboard messages.
        if(!lasso_session_->pointer_down&&(e->key()==Qt::Key_Escape||e->key()==Qt::Key_Return||e->key()==Qt::Key_Enter))try{
            if(e->key()==Qt::Key_Escape)back_lasso_point();else commit_lasso();
        }catch(const std::exception& error){const QPointer<Canvas> alive(this);const auto report=this->error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(error.what()));}
        e->accept();return;
    }
    if(filter_tool_session_&&filter_tool_session_->pen_type>=2&&contour_edit_key(e->key())){
        try{
            if(!filter_tool_target_matches())throw std::runtime_error("范围工具的目标、选区或视图已改变，手势已取消。");
            if(e->key()!=Qt::Key_Escape)commit_filter_tool(previous_,previous_pressure_,e->modifiers());
            else back_filter_tool_point();
        }catch(const std::exception& error){const QPointer<Canvas> alive(this);const auto report=this->error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(error.what()));}
        e->accept();return;
    }
    if(e->key()==Qt::Key_Escape){cancel_gesture();e->accept();}else QWidget::keyPressEvent(e);
}
void Canvas::keyReleaseEvent(QKeyEvent* e){
#ifdef Q_OS_MACOS
    if(e->key()==Qt::Key_Alt&&e->nativeVirtualKey()==0x3a){stylos_left_option_=false;position_drawing_cursor(drawing_cursor_.position,e->modifiers()&~Qt::AltModifier);}
#endif
    if(e->key()==Qt::Key_Space&&!e->isAutoRepeat()){space_hand_down_=false;}
    if(spuit_session_&&spuit_session_->borrowed&&e->key()==Qt::Key_Alt&&!e->isAutoRepeat()){
        end_spuit();e->accept();return;
    }
    if(wand_nudge_session_&&e->key()>=Qt::Key_Left&&e->key()<=Qt::Key_Down){
        if(!e->isAutoRepeat())finish_wand_nudge();e->accept();return;
    }
    if(guide_edit_session_){e->accept();return;}
    if(layer_move_session_&&layer_move_session_->keyboard&&e->key()>=Qt::Key_Left&&e->key()<=Qt::Key_Down){
        if(!e->isAutoRepeat())try{finish_layer_move();}
        catch(const std::exception& exception){const QPointer<Canvas> alive(this);const auto report=error;cancel_gesture();report_if_alive(alive,report,QString::fromUtf8(exception.what()));}
        e->accept();return;
    }
    QWidget::keyReleaseEvent(e);
}
}
