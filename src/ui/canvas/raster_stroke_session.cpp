#include "canvas.hpp"
#include "edit_target_snapshot.hpp"
#include "../options/eraser_options.hpp"
#include "retas/raster_stroke_session.hpp"
#include "retas/pencil_stroke.hpp"
#include "retas/raster_stroke_geometry.hpp"
#include <QPointer>
#include <QElapsedTimer>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace paintman {
namespace {
double stroke_pressure(qreal pressure,const retas::PressureSetting& setting,bool tablet,bool remap){
    if(!std::isfinite(pressure))throw std::invalid_argument("笔压输入无效。");
    if(remap)return retas::remap_pressure(setting,double(pressure),tablet?retas::PressureInputSource::Tablet:retas::PressureInputSource::Mouse);
    return int(std::clamp(double(pressure),0.0,1.0)*255.0)/255.0;
}
void report_stroke(const QPointer<Canvas>& alive,const std::function<void(QString)>& report,QString message) noexcept{
    if(alive&&report)try{report(std::move(message));}catch(...){}
}
retas::RasterStrokeTargetContext stroke_target(const retas::Document& document,int plane_index=-1){
    const auto& data=document.data;
    if(data.current_layer<0||data.current_layer>=int(data.layers.size()))throw std::invalid_argument("请选择可编辑的光栅图层。");
    const auto& layer=data.layers[std::size_t(data.current_layer)];
    if(layer.current_plane<0||layer.current_plane>=int(layer.planes.size()))throw std::invalid_argument("请选择可编辑的光栅平面。");
    const auto& plane=layer.planes[std::size_t(plane_index<0?layer.current_plane:plane_index)];
    if(layer.opaque||plane.opaque||!plane.raster||!retas::raster_stroke_surface_supported(*plane.raster))throw std::invalid_argument("笔刷需要已解码的标准光栅平面。");
    // Common archive +20/+28 are flags[0]/flags[1]. Native +1c is a
    // constructor-default 1 for the rebuild's ordinary decoded objects.
    // Do not reinterpret serialized flags[0] as the constructor state.
    retas::RasterStrokeTargetContext target;
    target.layer_state_20=layer.common.flags[0]!=0;target.layer_state_28=layer.common.flags[1]!=0;
    target.plane_state_20=plane.common.flags[0]!=0;target.plane_state_28=plane.common.flags[1]!=0;
    if(plane_index>=0)target.plane_state_20=plane.common.flags[0]==1;
    target.layer_vslot50_flags=layer.family;target.plane_family=plane.family;
    if(!retas::raster_stroke_target_eligible(target))throw std::invalid_argument("当前图层或平面的状态不允许笔刷绘制。");
    if((plane.family&0xf0000000u)!=0x10000000u)
        throw std::invalid_argument("当前笔刷会话需要光栅目标平面。");
    const auto dpi=plane.raster->resolution;
    if(!std::isfinite(dpi)||dpi<=0||dpi!=plane.common.resolution||!std::isfinite(layer.common.resolution)||layer.common.resolution<=0||!std::isfinite(data.base.dpi)||data.base.dpi<=0)
        throw std::invalid_argument("笔刷目标的分辨率无效或平面元数据与光栅不一致。");
    const auto x=std::int64_t(layer.common.x),y=std::int64_t(layer.common.y);
    if(x+plane.raster->width>std::numeric_limits<int>::max()||y+plane.raster->height>std::numeric_limits<int>::max())
        throw std::invalid_argument("笔刷目标的位置超出支持范围。");
    target.owner_dpi=layer.common.resolution;target.alpha_plane=plane.common.opacity_mode==4;target.white_key=plane.common.opacity_mode==5;target.caller_allows_mask=true;
    return target;
}
}

struct Canvas::RasterStrokeViewSession {
    std::shared_ptr<retas::Document> owner;
    std::string tool;
    bool eraser{};
    std::uint64_t generation{},selection_generation{};
    std::uint64_t attached_generation{};
    std::shared_ptr<const retas::AttachedTemporaryLayers> empty_attached;
    double document_dpi{};
    std::uint64_t mask_generation{};
    bool mixed_dpi{};
    int layer{},plane{};
    std::uint32_t layer_family{},plane_family{};
    retas::CommonElement layer_common,plane_common;
    EditTargetSnapshot target;
    QTransform viewport;
    QSize viewport_size;
    QPoint origin;
    QPoint attached_origin;
    retas::CommonElement attached_vector_geometry;
    std::shared_ptr<retas::RasterStrokeSession> stroke;
    struct Target {int index;retas::CommonElement common;std::uint32_t family;std::shared_ptr<retas::RasterStrokeSession> stroke;};
    std::vector<Target> targets;
    QElapsedTimer elapsed;
    PreviewCandidate original_preview;
    bool original_color_check{},original_check_rgb{};
    explicit RasterStrokeViewSession(const std::shared_ptr<retas::Document>& document):owner(document),target(*document){}
};

bool Canvas::raster_stroke_target_matches() const{
    const auto& s=raster_stroke_session_;
    if(!s||!document||document!=s->owner||tool!=s->tool||!drawing_||!before_||before_->owner!=s->owner
        ||document->state_generation()!=s->generation||document->region_selection_generation()!=s->selection_generation||document->attached_temporary_generation()!=s->attached_generation
        ||!s->target.matches(*document)||document->data.base.dpi!=s->document_dpi||document_to_viewport()!=s->viewport||size()!=s->viewport_size)return false;
    if(document->region_selection.mask&&document->region_selection.mask->mutation_generation()!=s->mask_generation)return false;
    const auto& layer=document->data.layers[std::size_t(s->layer)];
    const auto& plane=layer.planes[std::size_t(s->plane)];
    const auto common_matches=[](const retas::CommonElement& a,const retas::CommonElement& b){
        return a.x==b.x&&a.y==b.y&&a.width==b.width&&a.height==b.height&&a.depth==b.depth
            &&a.resolution==b.resolution&&a.flags==b.flags&&a.opacity==b.opacity&&a.opacity_mode==b.opacity_mode&&a.color==b.color;
    };
    if(layer.opaque||plane.opaque||layer.family!=s->layer_family||plane.family!=s->plane_family
        ||!common_matches(layer.common,s->layer_common)||!common_matches(plane.common,s->plane_common)||!plane.raster)return false;
    for(const auto& target:s->targets){
        const auto& p=layer.planes[std::size_t(target.index)];
        if(p.opaque||p.family!=target.family||!common_matches(p.common,target.common)||!p.raster)return false;
        const auto& source=target.stroke->source();const auto& live=*p.raster;
        if(live.width!=source.width||live.height!=source.height||live.depth!=source.depth||live.resolution!=source.resolution
            ||live.color_order!=source.color_order||live.tiles!=source.tiles)return false;
    }return true;
}

void Canvas::begin_raster_stroke(QPointF point,qreal pressure,Qt::KeyboardModifiers modifiers,int detail_target){
    if(!document||raster_stroke_session_)return;
    const bool pencil=tool=="PNCL",eraser=tool=="ERAS"||detail_target>=0;
    if(!pencil&&!eraser&&tool!="BRSH"&&tool!="ABRS")throw std::invalid_argument("当前工具不能启动光栅绘制会话。");
    const auto erase_options=eraser&&tool=="PEN "?current_stylos_eraser_settings():eraser_tool_settings;
    auto target=stroke_target(*document,detail_target);
    target.target_state_4b0=snap_settings_.rulers;
    target.target_state_4a8=snap_settings_.grid;target.target_state_4ac=snap_settings_.guides;
    retas::RasterStrokeRuntime runtime;
    if(pencil)runtime=retas::configure_pencil_stroke(target);
    else if(eraser){
        target.physical_width=fill_settings.use_mm_for_tools!=0;
        runtime=retas::configure_eraser_stroke(erase_options,target,int(std::round(zoom()*4096)),bool(modifiers&Qt::AltModifier));
    }else{
        target.physical_width=fill_settings.use_mm_for_tools!=0;
        const retas::RasterStrokeSettings& settings=tool=="BRSH"
            ?static_cast<const retas::RasterStrokeSettings&>(brush_tool_settings)
            :static_cast<const retas::RasterStrokeSettings&>(airbrush_tool_settings);
        runtime=retas::configure_raster_stroke(settings,target);
    }
    auto session=std::make_shared<RasterStrokeViewSession>(document);
    session->tool=tool;session->eraser=eraser;session->generation=document->state_generation();session->selection_generation=document->region_selection_generation();
    session->document_dpi=document->data.base.dpi;
    if(document->region_selection.mask)session->mask_generation=document->region_selection.mask->mutation_generation();
    session->layer=document->data.current_layer;
    const auto& layer=document->data.layers[std::size_t(session->layer)];session->plane=detail_target<0?layer.current_plane:detail_target;
    const auto& plane=layer.planes[std::size_t(session->plane)];
    session->layer_family=layer.family;session->plane_family=plane.family;
    session->layer_common=layer.common;session->plane_common=plane.common;
    session->origin={layer.common.x,layer.common.y};session->viewport=document_to_viewport();session->viewport_size=size();
    auto local=point-session->origin;
    if(eraser&&!runtime.target_flags)local={retas::raster_stroke_detail::temp_grid_coordinate(local.x()),retas::raster_stroke_detail::temp_grid_coordinate(local.y())};
    auto seed=options.color;
    std::optional<retas::Pixel> writeback_color;
    if(!pencil&&!eraser&&target.alpha_plane){
        const auto gray=std::uint16_t((4897u*seed.r+9611u*seed.g+1876u*seed.b)>>14);
        writeback_color=retas::Pixel{65535,65535,65535,gray};
    }else if(!pencil&&!eraser&&plane.raster->depth==1&&seed.r==65535&&seed.g==65535&&seed.b==65535)writeback_color=retas::Pixel{};
    if(pencil){
        //Initial lookup uses __ftol2 truncation independently of the walker;
        //native guarded reads return BLACK/A0 for sparse or outside starts.
        if(!std::isfinite(local.x())||!std::isfinite(local.y())||std::abs(local.x())>retas::capacity::extent||std::abs(local.y())>retas::capacity::extent)
            throw std::invalid_argument("铅笔起点超出有效坐标范围。");
        std::optional<retas::Pixel> fixed;
        if(plane.common.flags[4]){
            const auto c=plane.common.color;
            fixed=retas::Pixel{std::uint16_t(c),std::uint16_t(c>>16),std::uint16_t(c>>32),std::uint16_t(c>>48)};
        }
        const auto lookup=[&](double n){const double v=std::trunc(n*(plane.raster->resolution/layer.common.resolution));
            if(!std::isfinite(v)||v<INT32_MIN||v>INT32_MAX)throw std::invalid_argument("铅笔起笔查询坐标超出范围。");return int(v);};
        const auto resolved=retas::resolve_pencil_raster_color(options.color,retas::raster_stroke_surface_pixel(*plane.raster,lookup(local.x()),lookup(local.y())),
            plane.raster->depth,target.alpha_plane,plane.family==0x11110001u,fixed,bool(modifiers&Qt::ShiftModifier));
        seed=resolved.seed;writeback_color=resolved.writeback;
    }
    std::vector<int> indices;
    if(eraser&&plane.common.opacity_mode!=4){
        for(std::size_t i=0;i<layer.planes.size();++i){const auto& p=layer.planes[i];
            if(p.common.flags[2]&&p.common.flags[1]&&p.common.flags[0]!=1)indices.push_back(int(i));}
    }else indices.push_back(session->plane);
    if(indices.empty()){gesture_snap_={};return;}
    for(int index:indices){
        const auto& p=layer.planes[std::size_t(index)];
        auto configured=runtime;
        if(eraser){auto context=stroke_target(*document,index);context.physical_width=target.physical_width;
            context.target_state_4b0=target.target_state_4b0;context.target_state_4a8=target.target_state_4a8;context.target_state_4ac=target.target_state_4ac;
            if(indices.size()>1)context.alpha_plane=false;
            configured=retas::configure_eraser_stroke(erase_options,context,int(std::round(zoom()*4096)),bool(modifiers&Qt::AltModifier));
            if(indices.size()>1)configured.operation_mode=1;}
        configured.surface_width=std::max(document->data.base.width(),layer.common.width);
        configured.surface_height=std::max(document->data.base.height(),layer.common.height);
        if(const auto& attached=document->attached_temporary_layers();attached&&attached->raster){
            configured.surface_width=std::max(configured.surface_width,attached->raster->common.width);configured.surface_height=std::max(configured.surface_height,attached->raster->common.height);
        }
        configured.surface_dpi=document->data.base.dpi;configured.copy_scale=p.raster->resolution/layer.common.resolution;
        session->mixed_dpi|=p.raster->resolution!=document->data.base.dpi||layer.common.resolution!=document->data.base.dpi;
        configured.view_scale_fixed=int(std::round(zoom()*4096));
        retas::Layer selection_owner;selection_owner.common=layer.common;selection_owner.common.resolution=document->data.base.dpi;
        const auto map_origin=[&](int n){const double v=std::trunc(double(n)*document->data.base.dpi/layer.common.resolution);
            if(!std::isfinite(v)||v<INT32_MIN||v>INT32_MAX)throw std::invalid_argument("笔触原点超出范围。");return int(v);};
        selection_owner.common.x=map_origin(layer.common.x);selection_owner.common.y=map_origin(layer.common.y);
        session->attached_origin={selection_owner.common.x,selection_owner.common.y};
        const retas::Raster selection_surface(configured.surface_width,configured.surface_height,8,configured.surface_dpi);
        auto selected=retas::raster_selection(*document,selection_owner,selection_surface,retas::RasterSelectionSource::BackingSurface);
        std::optional<retas::RasterStrokeConstraints> constraints;
        if(configured.target_flags)constraints=retas::capture_raster_stroke_constraints(document->data,document->guide,document->grid,
            {snap_settings_.guides&&guide_visible,snap_settings_.grid&&grid_visible,snap_settings_.rulers},
            {double(layer.common.x),double(layer.common.y)},zoom());
        auto stroke=std::make_shared<retas::RasterStrokeSession>(*p.raster,configured,seed,std::move(selected),eraser?retas::RasterStrokeSink::Eraser:retas::RasterStrokeSink::Color,writeback_color,std::move(constraints));
        const auto result=stroke->begin({local.x(),local.y()},pencil?1.0:stroke_pressure(pressure,*pressure_setting,tablet_active_,tool=="BRSH"||tool=="ABRS"));
        if(!result.handled)throw std::runtime_error(result.error);if(result.cancelled)return;
        session->targets.push_back({index,p.common,p.family,std::move(stroke)});
    }
    session->stroke=session->targets.front().stroke;
    session->attached_vector_geometry.width=document->data.base.width();session->attached_vector_geometry.height=document->data.base.height();
    session->attached_vector_geometry.resolution=document->data.base.dpi;
    // 43AD80 chooses depth from the bootstrap tool: PNCL=8, otherwise=1.
    // Subsequent bindings retain that carrier's independent geometry/depth.
    session->attached_vector_geometry.depth=pencil?8:1;
    if(const auto& attached=document->attached_temporary_layers();attached&&attached->vector)session->attached_vector_geometry=attached->vector->common;
    auto initial_attached=session->stroke->temporary_layers({session->attached_origin.x(),session->attached_origin.y()},&session->attached_vector_geometry);
    auto empty_attached=std::make_shared<retas::AttachedTemporaryLayers>(retas::make_attached_temporary_layers(session->attached_vector_geometry.width,session->attached_vector_geometry.height,session->attached_vector_geometry.resolution,session->attached_vector_geometry.depth));
    empty_attached->vector->common=initial_attached->vector->common;
    empty_attached->raster=initial_attached->raster;empty_attached->raster->planes[0].raster->tiles.clear();
    if(empty_attached->vector)empty_attached->vector->common.flags[1]=0;if(empty_attached->raster)empty_attached->raster->common.flags[1]=0;
    session->empty_attached=std::move(empty_attached);
    before_=GestureBaseline{document,session->generation,document->data,session->selection_generation};
    session->original_preview.normal=cached_;session->original_preview.layers=preview_layers_;
    session->original_preview.check_source=color_check_source_cached_;session->original_preview.check=color_check_cached_;
    session->original_preview.scene=preview_scene_;session->original_preview.helper=floating_preview_;session->original_preview.key=floating_preview_key_;
    session->original_color_check=color_check_;session->original_check_rgb=paint_check_rgb_;session->elapsed.start();
    raster_stroke_session_=std::move(session);drawing_=true;gesture_damage_={};raster_gesture_changed_=false;
    document->publish_attached_temporary_layers(std::move(initial_attached));raster_stroke_session_->attached_generation=document->attached_temporary_generation();
    start_=previous_=point;previous_pressure_=pressure;
    preview_raster_stroke();
}

void Canvas::preview_raster_stroke(){
    if(!raster_stroke_target_matches())throw std::runtime_error("绘制目标、选区或视图已改变，旧笔刷会话已终止。");
    const auto s=raster_stroke_session_;auto attached=s->stroke->temporary_layers({s->attached_origin.x(),s->attached_origin.y()},&s->attached_vector_geometry);QRect damage;auto data=s->owner->data;
    for(const auto& target:s->targets){const auto local=target.stroke->dirty();
        damage=damage.united(QRect(local.x+s->origin.x(),local.y+s->origin.y(),local.width,local.height));
        data.layers[std::size_t(s->layer)].planes[std::size_t(target.index)].raster=target.stroke->raster();}
    if(damage.isEmpty()){s->owner->publish_attached_temporary_layers(std::move(attached));s->attached_generation=s->owner->attached_temporary_generation();return;}
    damage=s->mixed_dpi?cached_.rect():damage.intersected(cached_.rect());if(damage.isEmpty()){s->owner->publish_attached_temporary_layers(std::move(attached));s->attached_generation=s->owner->attached_temporary_generation();return;}
    auto candidate=prepare_preview_data(s->owner,data,s->owner->floating_selection(),damage,color_check_);
    prepare_preview_write(candidate);
    publish_preview(std::move(candidate),false);
    s->owner->publish_attached_temporary_layers(std::move(attached));s->attached_generation=s->owner->attached_temporary_generation();
    rendered_pixels+=std::uint64_t(damage.width())*damage.height();gesture_damage_=gesture_damage_.united(damage);
    // Scratch belongs to this view. Shared document observers are notified only
    // after commit, so they never treat an uncommitted preview as saved content.
    update();
}

bool Canvas::move_raster_stroke(QPointF point,qreal pressure){
    if(!raster_stroke_target_matches())throw std::runtime_error("绘制目标、选区或视图已改变，旧笔刷会话已终止。");
    const auto s=raster_stroke_session_;auto local=point-s->origin;
    if(s->eraser&&!s->stroke->runtime().target_flags)local={retas::raster_stroke_detail::temp_grid_coordinate(local.x()),retas::raster_stroke_detail::temp_grid_coordinate(local.y())};
    for(const auto& target:s->targets){
        const auto result=point==previous_&&target.stroke->runtime().stationary_repeat
            ?target.stroke->repeat({local.x(),local.y()},double(s->elapsed.elapsed()),stroke_pressure(pressure,*pressure_setting,tablet_active_,tool=="BRSH"||tool=="ABRS"))
            :target.stroke->append({local.x(),local.y()},(s->tool=="PNCL"?1.0:stroke_pressure(pressure,*pressure_setting,tablet_active_,tool=="BRSH"||tool=="ABRS")));
        if(!result.handled)throw std::runtime_error(result.error);
        if(result.cancelled){cancel_raster_stroke();return false;}
    }
    previous_=point;previous_pressure_=pressure;
    preview_raster_stroke();
    return true;
}

void Canvas::finish_raster_stroke(QPointF point,qreal pressure){
    if(!raster_stroke_target_matches())throw std::runtime_error("绘制目标、选区或视图已改变，旧笔刷会话已终止。");
    const auto s=raster_stroke_session_;const auto owner=s->owner;auto local=point-s->origin;
    if(s->eraser&&!s->stroke->runtime().target_flags)local={retas::raster_stroke_detail::temp_grid_coordinate(local.x()),retas::raster_stroke_detail::temp_grid_coordinate(local.y())};
    bool any_changed=false;QRect damage;
    for(const auto& target:s->targets){
        const auto result=target.stroke->finish({local.x(),local.y()},(s->tool=="PNCL"?1.0:stroke_pressure(pressure,*pressure_setting,tablet_active_,tool=="BRSH"||tool=="ABRS")));
        if(!result.handled)throw std::runtime_error(result.error);
        if(result.cancelled){cancel_raster_stroke();return;}
        any_changed|=target.stroke->changed();const auto b=target.stroke->dirty();
        damage=damage.united(QRect(b.x+s->origin.x(),b.y+s->origin.y(),b.width,b.height));
    }
    if(!any_changed){cancel_raster_stroke();return;}
    auto staged=*owner;
    staged.publish_attached_temporary_layers(s->empty_attached);
    for(const auto& target:s->targets)if(target.stroke->changed()){
        auto& p=staged.data.layers[std::size_t(s->layer)].planes[std::size_t(target.index)];
        p.raster=target.stroke->raster();p.pixels_changed=true;
    }
    staged.commit(owner->data,s->eraser?"橡皮":s->tool=="PNCL"?"铅笔":s->tool=="ABRS"?"喷枪":"画笔",retas::HistorySelection::PreserveCurrent);
    damage=damage.intersected(cached_.rect());
    if(s->mixed_dpi)damage=cached_.rect();
    // Rendering and COW allocation finish before publishing document/history.
    auto preview=prepare_preview_data(owner,staged.data,owner->floating_selection(),damage,color_check_);prepare_preview_write(preview);
    static_assert(std::is_nothrow_swappable_v<retas::Document>);std::swap(*owner,staged);
    publish_preview(std::move(preview),false);
    raster_stroke_session_.reset();before_.reset();drawing_=false;gesture_snap_={};raster_gesture_changed_=false;gesture_damage_={};
    previous_pressure_=1;const auto serial=++fill_session_serial_;
    const QPointer<Canvas> alive(this);const auto notify=pixels_changed;const auto notify_changed=changed;const auto report=error;
    const auto current=[&]{return alive&&document==owner&&fill_session_serial_==serial;};
    if(QWidget::mouseGrabber()==this)releaseMouse();
    if(!current())return;
    update();
    if(notify)try{notify(damage);}catch(const std::exception& e){report_stroke(alive,report,QString::fromUtf8(e.what()));}catch(...){}
    if(!current())return;
    if(notify_changed)try{notify_changed();}catch(const std::exception& e){report_stroke(alive,report,QString::fromUtf8(e.what()));}catch(...){}
}

void Canvas::cancel_raster_stroke(){
    const auto s=raster_stroke_session_;if(!s)return;
    const auto damage=gesture_damage_;const auto owner=s->owner;
    const bool restore_cache=raster_stroke_target_matches()&&color_check_==s->original_color_check&&paint_check_rgb_==s->original_check_rgb;
    for(const auto& target:s->targets)target.stroke->cancel();detach_raster_stroke_temporaries();raster_stroke_session_.reset();before_.reset();drawing_=false;gesture_snap_={};raster_gesture_changed_=false;
    gesture_damage_={};previous_pressure_=1;tablet_active_=false;last_tablet_pressure_=1;
    const auto serial=++fill_session_serial_;const QPointer<Canvas> alive(this);const auto report=error;
    if(QWidget::mouseGrabber()==this)releaseMouse();
    if(!alive||fill_session_serial_!=serial)return;
    // Document was never changed by the scratch stream. Refresh from whatever
    // live state now exists, preserving external edits, selection and redo.
    if(document==owner&&!damage.isEmpty()){
        if(restore_cache){publish_preview(std::move(s->original_preview),true);}
        else try{refresh_region(damage);}catch(const std::exception& e){report_stroke(alive,report,QString::fromUtf8(e.what()));}
    }
    if(alive&&fill_session_serial_==serial)update();
}
void Canvas::detach_raster_stroke_temporaries()noexcept{
    const auto& s=raster_stroke_session_;if(s&&s->owner&&s->owner->attached_temporary_generation()==s->attached_generation)s->owner->publish_attached_temporary_layers(s->empty_attached);
}

}
