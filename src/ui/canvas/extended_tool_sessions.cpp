#include "canvas.hpp"
#include "../options/stylos_pen_options.hpp"
#include "../options/eraser_options.hpp"
#include "../../vector/geometry/vector_temporary_coordinates.hpp"
#include "../../tools/vector/stylos_filter_range.hpp"
#include "retas/vector_eraser_stroke.hpp"
#include "retas/airbrush_effect_tool.hpp"
#include "../../tools/vector/stylos_pen_magnet.hpp"
#include "retas/raster_stroke_constraints.hpp"
#include "tool_pointer_geometry.hpp"
#include "retas/numeric.hpp"
#include "../preference_settings.hpp"
#include "retas/tool_preferences.hpp"
#include <QPainter>
#include <QGuiApplication>
#include <QPainterPath>
#include <QPointer>
#include <QTimer>
#include <cmath>
#include <numbers>
#include <bit>
#ifdef Q_OS_MACOS
#include <CoreGraphics/CGEventSource.h>
#endif

namespace paintman {
namespace {
#ifdef Q_OS_MACOS
constexpr auto stylos_platform=retas::StylosInputPlatform::MacI386;
#else
constexpr auto stylos_platform=retas::StylosInputPlatform::Win32;
#endif

bool pen_shift([[maybe_unused]] Qt::KeyboardModifiers modifiers){
#ifdef Q_OS_MACOS
    constexpr CGKeyCode left_shift=0x38;
    return CGEventSourceKeyState(kCGEventSourceStateCombinedSessionState,left_shift);
#else
    return modifiers.testFlag(Qt::ShiftModifier);
#endif
}
int coordinate(double n){if(!std::isfinite(n)||n<INT32_MIN||n>INT32_MAX)throw std::invalid_argument("工具坐标超出范围");return int(n);}
std::uint64_t color(retas::Pixel p){return std::uint64_t(p.r)|(std::uint64_t(p.g)<<16)|(std::uint64_t(p.b)<<32)|(std::uint64_t(p.a)<<48);}
double heading(QPointF delta){if(delta.isNull())return 90;double angle=std::atan2(delta.y(),delta.x())*double(std::bit_cast<float>(0x42652ee0u));if(angle<0)angle+=360;return angle;}
}
QPointF constrain_tool_angle(QPointF anchor,QPointF tip,double scale,retas::StylosInputPlatform platform){
    using retas::numeric_detail::binary64;
    const auto delta=tip-anchor;
    const auto radius=std::sqrt(binary64(binary64(delta.x()*delta.x())+binary64(delta.y()*delta.y())));
    int degrees{};
    const bool mac=platform==retas::StylosInputPlatform::MacI386;
    if(mac){
        // 1DA6D0 takes atanf of the narrowed slope, then uses SSE single precision.
        float angle=delta.y()<0?270.f:90.f;
        if(delta.x()!=0){
            angle=std::atan(float(delta.y()/delta.x()))*180.f/std::numbers::pi_v<float>;
            if(delta.x()<0)angle+=180.f;else if(angle<0)angle+=360.f;
        }
        degrees=(coordinate(float(angle+22.5f))/45)*45;
    }else{
        double angle=delta.y()<0?270.:90.;
        if(delta.x()!=0){
            angle=std::atan(delta.y()/delta.x())*double(std::bit_cast<float>(0x42652ee0u));
            if(delta.x()<0)angle+=180.;else if(angle<0)angle+=360.;
        }
        degrees=(coordinate(angle+22.5)/45)*45;
    }
    switch(degrees){case 0:return anchor+QPointF(radius,0);case 90:return anchor+QPointF(0,radius);case 180:return anchor-QPointF(radius,0);case 270:return anchor-QPointF(0,radius);}
    const float radians=mac?float(degrees)*std::numbers::pi_v<float>/180.f:
        float(degrees)*std::bit_cast<float>(0x3c8efa35u);
    const auto component=[&](double value){return scale>0?coordinate(coordinate(value/scale)*scale):coordinate(value);};
    return anchor+QPointF(component(std::cos(double(radians))*radius),component(std::sin(double(radians))*radius));
}
bool Canvas::stylos_angle_shift(Qt::KeyboardModifiers modifiers) const {
#ifdef Q_OS_MACOS
    return (stylos_left_shift_&&modifiers.testFlag(Qt::ShiftModifier))||pen_shift(modifiers);
#else
    return modifiers.testFlag(Qt::ShiftModifier);
#endif
}

namespace {
template<class Result>void admitted(const Result& result){if(!result.error.empty())throw std::invalid_argument(result.error);}
}
struct Canvas::ExtendedGesture {
    std::shared_ptr<retas::Document> owner;
    std::uint64_t generation{};
    struct PenStroke {
        retas::StylosPenSettings settings;
        retas::VectorBrushStrokeView view;
        std::vector<retas::VectorBrushStrokeSample> samples;
        std::uint64_t color{},preview_color{},layer_id{},plane_id{};
        bool vector_antialias{};
        std::unique_ptr<retas::StylosStrokePreview> preview;
        void append(QPointF point,double value,bool shift){
            if(samples.size()>=65530)throw std::length_error("钢笔采样点过多");
            samples.push_back({{point.x(),point.y()},value,shift});
        }
    };
    std::optional<PenStroke> pen;
    struct EraseStroke {
        retas::EraserSettings settings;
        retas::VectorEraserStrokeView view;
        std::vector<retas::VectorEraserStrokeSample> samples;
        std::vector<std::size_t> targets;
        std::vector<std::uint64_t> target_ids;
        std::uint64_t owner_id{},current_plane_id{},preview_color{};
        bool vector_antialias{};
        std::unique_ptr<retas::StylosStrokePreview> preview;
        void append(QPointF point,double value){
            if(samples.size()>=65530)throw std::length_error("橡皮采样点过多");
            samples.push_back({{point.x(),point.y()},value});
        }
    };
    std::optional<EraseStroke> eraser;
    std::uint64_t attached_generation{};
    int remaining_mouse_polls{};
    QPointF retained_point;
    double retained_pressure{};
    bool tablet_queue_drained{};
    std::shared_ptr<const retas::AttachedTemporaryLayers> cleared;
    QTransform viewport;
    QPointF origin,anchor,tip,anchor_client;
    std::unique_ptr<retas::StylosLinePushSession> push;
    double push_scale{1};
    retas::VectorFaceVertex push_point(QPointF page)const{
        const auto p=(page-origin)*push_scale;
        return {coordinate(p.x()),coordinate(p.y())};
    }
    QSizeF radial_radii;
    QPolygonF shape_outline;
    QRect line_damage,previous_stroke_damage;
    std::unique_ptr<retas::LineCurveToolSession> line;
    std::unique_ptr<retas::ShapeToolSession> shape;
    std::unique_ptr<retas::PolylineToolSession> polyline;
    std::unique_ptr<retas::GradationToolSession> gradation;
    std::unique_ptr<retas::StampToolSession> stamp;
    std::unique_ptr<retas::AirbrushEffectToolSession> airbrush_effect;
    retas::ShapeToolSettings shape_settings;
    std::optional<retas::vector_brush_detail::LineMagnet> line_magnet;
    double magnet_scale{1};
    QPointF magnet(QPointF raw){
        if(!line_magnet)return raw;
        const auto hit=line_magnet->find({coordinate(raw.x()*magnet_scale),coordinate(raw.y()*magnet_scale)});
        return hit?QPointF(hit->x/magnet_scale,hit->y/magnet_scale):raw;
    }
    bool line_preview{},minimum_width{},antialias{},temporary_display_unavailable{};
    bool overlay_configured{},rotating{},axis_lock{},radial{},rotation_latched{true},pointer_down{true};
    float rotation_base{};
    QPointF local(QPointF point) const {return (viewport.inverted().map(point)-origin)*16;}
};
std::string Canvas::pointer_tool([[maybe_unused]] Qt::KeyboardModifiers modifiers)const{
    if(filter_tool_session_&&filter_tool_session_->selected_tool==tool)return filter_tool_session_->tool;
    if(extended_gesture_)return extended_gesture_->eraser?"ERAS":tool;
    const bool drawing_borrow=(tool=="ERAS"||tool=="LINE"||tool=="CURV")&&document&&
        retas::stylos_filter_detail::is_drawing(document->data);
    if(tool!="PEN "&&!drawing_borrow)return tool;
#ifdef Q_OS_MACOS
    const bool join=(stylos_left_option_&&modifiers.testFlag(Qt::AltModifier))||CGEventSourceKeyState(kCGEventSourceStateCombinedSessionState,0x3a);
#else
    const bool join=modifiers.testFlag(Qt::AltModifier);
#endif
    if(join)return "JINT";
    return tool=="PEN "&&tablet_active_&&tablet_eraser_tip_?"ERAS":tool;
}
bool Canvas::begin_extended(QPointF point,qreal pressure,Qt::KeyboardModifiers modifiers){
    const auto tool=pointer_tool(modifiers);
    const QPointer<Canvas> alive(this);
    if(!extended_gesture_){
        if(!settle_other_views()||!alive||!document||!settle_floating_content()||!alive||!document)return false;
        const auto& data=document->data;if(data.current_layer<0||data.current_layer>=int(data.layers.size())||!data.active_plane())return false;
        const auto& layer=data.layers[data.current_layer];
        const auto attached_before=document->attached_temporary_layers();
        const auto initial_generation=document->attached_temporary_generation();
        const auto* prior_geometry=retas::vector_temporary_detail::attached(attached_before);

        auto session=std::make_shared<ExtendedGesture>();session->owner=document;session->generation=document->state_generation();session->overlay_configured=snap_settings_.guides||snap_settings_.grid;session->viewport=document_to_viewport();session->origin={double(layer.common.x),double(layer.common.y)};session->anchor=session->tip=(tool=="LINE"||tool=="SHAP")?(begin_snap(point)-session->origin)*16:session->local(point);
        session->anchor_client=session->viewport.map(session->origin+session->anchor/16);
        const bool metric=PreferenceSettings().value("PrefInfo/UseMmForTool",0).toInt()!=0;
        const auto* plane=data.active_plane();const retas::ToolMaterialEnvironment environment{plane->family,plane->common.opacity_mode,plane->common.depth};
        const int magnet_on=tool=="SHAP"?shape_tool_settings.magnet_on:tool=="PLLN"?polyline_tool_settings.magnet_on:(tool=="LINE"||tool=="CURV")?line_tool_settings.magnet_on:0;
        if(magnet_on&&(layer.family&0x20000000u)){const int power=tool=="SHAP"?shape_tool_settings.magnet_power:tool=="PLLN"?polyline_tool_settings.magnet_power:line_tool_settings.magnet_power;session->line_magnet.emplace(layer,power,data.dga?stylos_platform:retas::StylosInputPlatform::Win32);session->magnet_scale=tool=="PLLN"?1:plane->common.resolution/layer.common.resolution/16.;if(!std::isfinite(session->magnet_scale)||session->magnet_scale<=0)throw std::invalid_argument("无效的磁吸坐标比例");}
        if(tool=="LINE"||tool=="CURV"||tool=="SHAP"||tool=="PLLN"){
            const auto overlay=session->overlay_configured?snap_client_point(point):std::optional<QPointF>{};session->anchor=overlay?(*overlay-session->origin)*16:session->local(point);
            if(!overlay&&(tool=="PLLN"||!session->overlay_configured))session->anchor=session->magnet(session->anchor);
            session->tip=session->anchor;session->anchor_client=session->viewport.map(session->origin+session->anchor/16);
        }
        const auto stroke_guides=[&](const retas::NativeViewport& view)->std::shared_ptr<const retas::StylosStrokeGuides>{
            const retas::SnapSettings snaps{snap_settings_.guides&&guide_visible,snap_settings_.grid&&grid_visible,snap_settings_.rulers};
            if(!snaps.guides&&!snaps.grid&&!snaps.rulers)return {};
            return std::make_shared<const retas::StylosStrokeGuides>(retas::capture_stylos_stroke_guides(
                data,document->guide,document->grid,snaps,layer.common,view));
        };
        if(tool=="LPUS"){
            if(!retas::can_stylos_line_push(data))return false;
            session->push_scale=plane->common.resolution/layer.common.resolution;
            session->push=std::make_unique<retas::StylosLinePushSession>(*document,line_push_settings,metric,session->push_point(document_point(point)),stylos_platform);
        }else if(tool=="ERAS"){
            const auto viewport=native_viewport_projection();
            if(!viewport)throw std::invalid_argument("矢量橡皮需要原生画布视图");
            auto& stroke=session->eraser.emplace();
            stroke.targets=retas::stylos_vector_eraser_targets(data);
            if(stroke.targets.empty())return false;
            if(std::ranges::all_of(stroke.targets,[&](auto i){return bool(layer.planes[i].raster);})){
                begin_raster_stroke(begin_snap(point),pressure,modifiers,int(stroke.targets.front()));
                return true;
            }
            for(const auto index:stroke.targets)stroke.target_ids.push_back(layer.planes[index].common.runtime_identity);
            stroke.owner_id=layer.common.runtime_identity;stroke.current_plane_id=plane->common.runtime_identity;
            stroke.settings=this->tool=="PEN "?current_stylos_eraser_settings():eraser_tool_settings;
            stroke.view.guides=stroke_guides(*viewport);
            stroke.view.viewport=*viewport;
            stroke.view.input_platform=stylos_platform;
            const auto area=drawable_rect();stroke.view.drawable_origin={area.x(),area.y()};
            stroke.view.mapper=viewport->layer_move_mapper();stroke.view.alt=modifiers&Qt::AltModifier;
            stroke.view.physical_width=PreferenceSettings().value("PrefInfo/UseMmForTool",1).toBool();
            stroke.view.minimum_width_on=PreferenceSettings().value("PrefInfo/ThickenTooThinLine",0).toBool();
            stroke.append(point,retas::remap_pressure(*pressure_setting,pressure,
                tablet_active_?retas::PressureInputSource::Tablet:retas::PressureInputSource::Mouse));
            PreferenceSettings saved;
            stroke.preview_color=retas::stylos_eraser_preview_color(data,transparent_view,
                saved.value("PrefInfo/TransColor",qulonglong(0xffffffffffff0000ull)).toULongLong());
            stroke.vector_antialias=saved.value("VecAntiAlias",1).toBool();
            stroke.preview=std::make_unique<retas::StylosStrokePreview>(layer,data.base,stroke.settings,stroke.view,stroke.samples.front(),std::stop_token{},prior_geometry);
        }else if(tool=="PEN "){
            if((layer.family!=0x22100000&&layer.family!=0x24400000)||layer.opaque||layer.common.flags[0]||
               !layer.common.flags[1]||plane->opaque||plane->common.flags[0]||!plane->common.flags[1]||
               (plane->family!=0x21210001&&plane->family!=0x21220001))
                throw std::invalid_argument("请选择可编辑的矢量作画线平面");
            const auto viewport=native_viewport_projection();
            if(!viewport)throw std::invalid_argument("钢笔需要原生画布视图");
            auto& pen=session->pen.emplace();
            pen.settings=current_stylos_pen_settings();
            pen.settings.input_platform=stylos_platform;
            PreferenceSettings saved;
            const bool byte_mask=saved.value("PrefInfo/AntiAliasTempLine",0).toBool();
            pen.vector_antialias=saved.value("VecAntiAlias",1).toBool();
            const bool minimum=saved.value("PrefInfo/ThickenTooThinLine",0).toBool();
            pen.view.temp_byte_mask=byte_mask;pen.view.vector_antialias=pen.vector_antialias;pen.view.minimum_width=minimum;
            pen.view.mapper=viewport->layer_move_mapper();
            if(!pen.settings.direct_draw)pen.settings.guides=stroke_guides(*viewport);
            const auto area=drawable_rect();pen.view.drawable_origin={area.x(),area.y()};
            pen.view.physical_width=PreferenceSettings().value("PrefInfo/UseMmForTool",1).toBool();
            pen.layer_id=layer.common.runtime_identity;pen.plane_id=plane->common.runtime_identity;
            pen.color=color(options.color);pen.preview_color=plane->common.flags[4]?plane->common.color:pen.color;
            pen.append(point,retas::remap_pressure(*pressure_setting,pressure,tablet_active_?retas::PressureInputSource::Tablet:retas::PressureInputSource::Mouse),pen_shift(modifiers));
            pen.preview=std::make_unique<retas::StylosStrokePreview>(layer,data.base,pen.settings,pen.view,
                pen.samples.front(),byte_mask,pen.vector_antialias,minimum,std::stop_token{},prior_geometry);
        }else if(tool=="ABEF"){
            if(!native_tool_view_supported())throw std::invalid_argument("柔化效果需要整数滚动的原生画布视图");
            PreferenceSettings saved;retas::AirbrushEffectSettings settings;
            settings.effect_size_mm=saved.value("Tool/AirBrushEffectTool/EffectSizeMm",1.0).toDouble();
            settings.effect_size_px=saved.value("Tool/AirBrushEffectTool/EffectSizePx",10).toInt();
            session->airbrush_effect=std::make_unique<retas::AirbrushEffectToolSession>(*document,settings,metric);
        }else if(tool=="STMP"){
            const retas::StampPoint p{coordinate(session->anchor.x()/16),coordinate(session->anchor.y()/16)};
            if(modifiers&Qt::AltModifier){stamp_tool->capture(document,std::size_t(data.current_layer),std::size_t(layer.current_plane),p);*stamp_source=document;return true;}
            session->stamp=stamp_tool->begin_sample(document,stamp_tool_settings,p,pressure,metric);
        }else if(tool=="GRAD"){auto settings=gradation_tool_settings;session->axis_lock=settings.angle_lock!=0;session->radial=settings.type==2;settings.angle_lock=0;session->gradation=std::make_unique<retas::GradationToolSession>(*document,settings,retas::GradationVectorOptions{document->application_vector_selection_flags.value_or(1)});}
        else if(tool=="PLLN"){auto settings=retas::project_polyline_tool_material(polyline_tool_settings,environment);settings.magnet_on=0;session->axis_lock=settings.angle_lock!=0;settings.angle_lock=0;session->polyline=std::make_unique<retas::PolylineToolSession>(*document,settings,metric,retas::PolylinePaintMaskOptions{PreferenceSettings().value("PrefInfo/ThickenTooThinLine",0).toInt()!=0,data.dga?stylos_platform:retas::StylosInputPlatform::Win32});}
        else if(tool=="SHAP"){session->shape_settings=retas::project_shape_tool_material(shape_tool_settings,environment);session->shape_settings.magnet_on=0;session->shape=std::make_unique<retas::ShapeToolSession>(*document,session->shape_settings,metric);}
        else {auto settings=line_tool_settings;settings.magnet_on=0;if(!(plane->family&0x10000000u))settings.pattern_rect=0;session->axis_lock=settings.angle_lock!=0;settings.angle_lock=0;session->line=std::make_unique<retas::LineCurveToolSession>(*document,tool=="CURV"?retas::VectorLineCurveKind::Quadratic:retas::VectorLineCurveKind::Line,settings,color(options.color),metric,data.dga?stylos_platform:retas::StylosInputPlatform::Win32);session->minimum_width=PreferenceSettings().value("PrefInfo/ThickenTooThinLine",0).toBool();
            session->antialias=PreferenceSettings().value("PrefInfo/AntiAliasTempLine",0).toBool();
            session->line->set_minimum_width(session->minimum_width);admitted(session->line->begin_raw({session->anchor.x(),session->anchor.y()}));}
        // The host dispatches the physical press to Begin and then to Move,
        // both at the same pressure. The core replay consumes these explicit callbacks.
        if(session->pen){
            auto& pen=*session->pen;const auto press=pen.samples.front();
            pen.samples.push_back(press);(void)pen.preview->move(press);
        }else if(session->eraser){
            auto& eraser=*session->eraser;const auto press=eraser.samples.front();
            eraser.samples.push_back(press);(void)eraser.preview->move({press.client,press.pressure});
        }
        if(session->pen||session->eraser){
            session->retained_point=point;
            session->retained_pressure=session->pen?session->pen->samples.front().pressure:session->eraser->samples.front().pressure;
            const auto geometry=retas::vector_temporary_detail::common(layer.common,data.base,prior_geometry);
            const int depth=session->pen&&session->pen->view.temp_byte_mask?8:1;
            session->cleared=retas::vector_temporary_detail::cleared(*document,geometry,depth,bool(session->pen));
            if(document!=session->owner||initial_generation!=document->attached_temporary_generation())
                throw std::logic_error("笔画开始期间临时图层已改变");
            if(session->pen)begin_pen_history();
            document->publish_attached_temporary_layers(session->cleared);
            session->attached_generation=document->attached_temporary_generation();
        }
        extended_gesture_=std::move(session);
        schedule_stylos_mouse_poll();
        update_drawing_cursor();
    }
    auto& session=*extended_gesture_;session.pointer_down=true;
    if(session.owner!=document||session.viewport!=document_to_viewport())throw std::logic_error("手势期间目标或视图已改变");
    auto point_raw=session.local(point);
    if(session.airbrush_effect){const auto p=document_point(point);admitted(session.airbrush_effect->append({p.x(),p.y()}));update();return true;}
    if(session.gradation&&session.radial&&session.rotating){session.rotation_latched=false;move_extended(point,pressure,modifiers);const auto result=session.gradation->finish(gradation_tool_settings);publish_extended(result.document_damage,result.performed,result.error);return true;}
    if(session.shape&&session.rotating){move_extended(point,pressure,modifiers);const auto result=session.shape->finish();publish_extended(result.document_damage,result.performed,result.error);return true;}
    if(session.polyline){const auto points=session.polyline->points();
        if(!points.empty()&&(session.axis_lock||(modifiers&Qt::ShiftModifier)))point_raw=session.local(constrain_tool_angle(session.viewport.map(session.origin+QPointF(points.back().x,points.back().y)/16),point,-1));
        if(points.empty())point_raw=session.anchor;else if(!(session.axis_lock||(modifiers&Qt::ShiftModifier))){if(const auto overlay=session.overlay_configured?snap_client_point(point):std::optional<QPointF>{})point_raw=(*overlay-session.origin)*16;else point_raw=session.magnet(point_raw);}
        if(points.size()>=2){const auto result=session.polyline->finish_near_start({coordinate(point_raw.x()),coordinate(point_raw.y())});if(session.polyline->finished()){publish_extended(result.document_damage,result.performed,result.error);return true;}admitted(result);}
        admitted(session.polyline->append_raw_point({coordinate(point_raw.x()),coordinate(point_raw.y())}));
    }else if(session.line&&session.line->stage()==retas::LineCurveToolStage::Control){const auto result=session.line->commit_control_raw({point_raw.x(),point_raw.y()});publish_extended(result.document_damage,result.performed,result.error);return true;}
    update();return true;
}
void Canvas::schedule_stylos_mouse_poll(){
    const auto& session=extended_gesture_;
    if(tablet_active_||!session||!session->pointer_down||(!session->pen&&!session->eraser))return;
    // A stationary mouse can fill the five-entry input mean. Schedule one
    // delivery per event-loop turn so new pointer positions can intervene.
    session->remaining_mouse_polls=5;
    stylos_mouse_poll_->start(0);
}
void Canvas::poll_stylos_pointer(bool draining){
    const auto session=extended_gesture_;
    if(!session||!session->pointer_down||(!session->pen&&!session->eraser))return;
    if(!tablet_active_&&session->remaining_mouse_polls<=0)return;
    const auto modifiers=QGuiApplication::keyboardModifiers();
    const auto p=session->retained_point;
    const auto pressure=draining?session->retained_pressure:retas::stylos_drag_pressure(session->retained_pressure);
    const auto& preview=session->pen?session->pen->preview:session->eraser->preview;
    if(!session->temporary_display_unavailable&&preview->redundant_poll({{p.x(),p.y()},pressure,pen_shift(modifiers)}))return;
    if(!tablet_active_&&--session->remaining_mouse_polls>0)stylos_mouse_poll_->start(0);
    move_extended(p,session->retained_pressure,modifiers,draining?StrokeDispatch::Drain:StrokeDispatch::Retained);
}
void Canvas::drain_stylos_tablet_release(QPointF point,qreal raw_pressure,Qt::KeyboardModifiers modifiers){
    const auto session=extended_gesture_;
    if(!tablet_active_||!session||!session->pointer_down||(!session->pen&&!session->eraser))return;
#ifdef Q_OS_MACOS
    poll_stylos_pointer(true);
    if(session!=extended_gesture_)return;
#endif
    // A Qt TabletRelease carries an actual tablet position and pressure.
    // Deliver its packet without the ordinary drag floor, before the final Up.
    const auto pressure=retas::remap_pressure(*pressure_setting,raw_pressure,retas::PressureInputSource::Tablet);
    move_extended(point,pressure,modifiers,StrokeDispatch::Drain);
    session->tablet_queue_drained=true;
}
void Canvas::move_extended(QPointF point,qreal pressure,Qt::KeyboardModifiers modifiers,StrokeDispatch phase){
    const auto session=extended_gesture_;auto& s=*session;if(s.owner!=document||s.viewport!=document_to_viewport())throw std::logic_error("手势期间目标或视图已改变");
    s.tip=s.local(point);
    if(s.push){
        if(!s.pointer_down)return;
        const auto d=s.push->move(s.push_point(document_point(point)));
        const QRect region=QRect(d.x,d.y,d.width,d.height).intersected(cached_.rect());
        if(!region.isEmpty()){
            auto candidate=prepare_preview_data(document,s.push->preview_data(),{},region,color_check_);
            prepare_preview_write(candidate);
            s.line_damage=s.line_damage.united(region);
            s.line_preview=true;
            publish_preview(std::move(candidate),false);
            update();
        }
        return;
    }
    const auto show_mask=[&](retas::StylosStrokePreview& preview,retas::VectorBrushStrokeSample sample,std::uint64_t color,bool aa){
        if(!s.pointer_down||s.temporary_display_unavailable||phase==StrokeDispatch::Drain)return;
        try{
            auto updated=preview.move(sample);
            if(!updated)return;
            const auto& data=document->data;
            const auto& layer=data.layers.at(std::size_t(data.current_layer));
            const auto origin=preview.origin();
            QRect damage;
            for(const auto& [tile,bytes]:updated->tiles)
                damage=damage.united(QRect(origin.x+tile.x*256,origin.y+tile.y*256,256,256));
            const auto bitmap=std::make_shared<const retas::Raster>(std::move(*updated));
            const auto held=retas::vector_temporary_detail::held(*s.cleared,bitmap,&preview.displayed_layer());
            if(session!=extended_gesture_)return;
            if(s.attached_generation!=document->attached_temporary_generation())throw std::logic_error("笔画预览的临时图层已改变");
            const auto changed=damage.united(s.previous_stroke_damage).intersected(cached_.rect());
            if(!changed.isEmpty()){
                retas::DrawingPreviewMask overlay{bitmap,
                    layer.common.runtime_identity,color,origin.x,origin.y,aa,bool(s.eraser)};
                const bool full=!preview_scene_;
                auto candidate=prepare_preview_data(document,data,{},full?cached_.rect():changed,color_check_,&overlay);
                if(!full)prepare_preview_write(candidate);
                if(session!=extended_gesture_)return;
                if(s.attached_generation!=document->attached_temporary_generation())throw std::logic_error("笔画预览的临时图层已改变");
                publish_preview(std::move(candidate),full);
                // A cleared tile still contains the held child compositor's
                // rounding until release or cancel restores the normal cache.
                s.line_damage=s.line_damage.united(full?cached_.rect():changed);
            }
            if(session!=extended_gesture_)return;
            if(s.attached_generation!=document->attached_temporary_generation())throw std::logic_error("笔画预览的临时图层已改变");
            document->publish_attached_temporary_layers(held);
            s.attached_generation=document->attached_temporary_generation();
            s.previous_stroke_damage=damage;s.line_preview=true;
            if(phase==StrokeDispatch::Retained&&!changed.isEmpty())update();
            return;
        }catch(const retas::UnsupportedPreview&){
            // The document may use the readable-format display fallback.
        }catch(const std::length_error&){
            // Preview has its own backing and budget. Release validates the edit independently.
        }
        s.temporary_display_unavailable=true;
        if(!s.line_damage.isEmpty())refresh_region(s.line_damage);
        s.line_damage={};s.line_preview=false;
    };
    const auto stroke_pressure=[&]{
        if(phase==StrokeDispatch::Drain)return double(pressure);
        if(phase==StrokeDispatch::Retained)return retas::stylos_drag_pressure(pressure);
        const auto mapped=retas::remap_pressure(*pressure_setting,pressure,
            tablet_active_?retas::PressureInputSource::Tablet:retas::PressureInputSource::Mouse);
        if(s.pointer_down){s.retained_point=point;s.retained_pressure=mapped;schedule_stylos_mouse_poll();}
        return s.pointer_down?retas::stylos_drag_pressure(mapped):mapped;
    };
    if(s.eraser){
        auto& stroke=*s.eraser;
        const auto* plane=document->data.active_plane();
        if(s.attached_generation!=document->attached_temporary_generation()||s.generation!=document->state_generation()||!plane||plane->common.runtime_identity!=stroke.current_plane_id)
            throw std::logic_error("橡皮手势期间目标已改变");
        const auto& layer=document->data.layers[document->data.current_layer];
        if(layer.common.runtime_identity!=stroke.owner_id)throw std::logic_error("橡皮手势期间图层已改变");
        for(std::size_t i=0;i<stroke.targets.size();++i)
            if(layer.planes.at(stroke.targets[i]).common.runtime_identity!=stroke.target_ids[i])
                throw std::logic_error("橡皮手势期间目标平面已改变");
        stroke.append(point,stroke_pressure());
        const auto& sample=stroke.samples.back();
        show_mask(*stroke.preview,{sample.client,sample.pressure},stroke.preview_color,stroke.vector_antialias);
        if(phase==StrokeDispatch::Event)update();return;
    }
    if(s.pen){
        const auto* plane=document->data.active_plane();
        if(s.attached_generation!=document->attached_temporary_generation()||s.generation!=document->state_generation()||!plane||plane->common.runtime_identity!=s.pen->plane_id||
           document->data.layers[document->data.current_layer].common.runtime_identity!=s.pen->layer_id)
            throw std::logic_error("钢笔手势期间目标已改变");
        auto& pen=*s.pen;
        pen.append(point,stroke_pressure(),pen_shift(modifiers));
        show_mask(*pen.preview,pen.samples.back(),pen.preview_color,pen.vector_antialias);
        if(phase==StrokeDispatch::Event)update();return;
    }
    if(s.airbrush_effect){admitted(s.airbrush_effect->move({s.tip.x()/16+s.origin.x(),s.tip.y()/16+s.origin.y()}));update();return;}
    const bool endpoint=s.line&&s.line->stage()==retas::LineCurveToolStage::Endpoint;
    const bool drawing_line=endpoint&&s.owner->data.dga;
    const bool shift=modifiers.testFlag(Qt::ShiftModifier);
    const bool line_angle=endpoint&&(s.axis_lock||(drawing_line?stylos_angle_shift(modifiers):shift));
    const bool shape_extent=s.shape&&!s.rotating;
    const bool constrained=line_angle||(s.polyline&&(s.axis_lock||shift))||
        (shape_extent&&(s.shape_settings.hv_rate_lock||shift));
    if((endpoint||shape_extent||s.polyline)&&!constrained){if(const auto overlay=s.overlay_configured?snap_client_point(point):std::optional<QPointF>{})s.tip=(*overlay-s.origin)*16;else if(s.polyline||!s.overlay_configured)s.tip=s.magnet(s.tip);}
    if(s.line){
        if(line_angle)s.tip=s.local(constrain_tool_angle(s.anchor_client,point,zoom_,
            drawing_line?stylos_platform:retas::StylosInputPlatform::Win32));
        const auto result=s.line->stage()==retas::LineCurveToolStage::Control?
            s.line->update_control_raw({s.tip.x(),s.tip.y()}):s.line->update_endpoint_raw({s.tip.x(),s.tip.y()});
        admitted(result);
        auto preview=document->data;auto& layer=preview.layers[preview.current_layer];
        if(layer.common.width>0&&layer.common.height>0){
            auto bits=s.line->temporary_raster(s.antialias,s.minimum_width);
            retas::Plane helper;helper.family=0x11210001;helper.common=layer.common;helper.common.flags={0,1,0,0,1};
            helper.common.opacity_mode=1;helper.common.depth=1;helper.common.resolution=bits.resolution;
            helper.common.width=bits.width;helper.common.height=bits.height;helper.common.color=s.line->material().runtime_color;
            const int scale=bits.width/layer.common.width;
            QRect damage;
            for(const auto& [tile,bytes]:bits.tiles){
                const QRect block(layer.common.x+tile.x*256/scale,layer.common.y+tile.y*256/scale,256/scale,256/scale);
                damage=damage.united(block);
            }
            const auto changed=damage.united(s.line_damage).intersected(cached_.rect());
            helper.raster=std::move(bits);
            if(layer.family&0x20000000u){retas::Layer overlay;overlay.family=0x10000100;overlay.common=layer.common;
                overlay.planes.push_back(std::move(helper));preview.layers.insert(preview.layers.begin()+preview.current_layer+1,std::move(overlay));}
            else layer.planes.insert(layer.planes.begin()+layer.current_plane+1,std::move(helper));
            if(!changed.isEmpty()){
                auto candidate=prepare_preview_data(document,preview,{},changed,color_check_);
                prepare_preview_write(candidate);publish_preview(std::move(candidate),false);
            }
            s.line_damage=damage;s.line_preview=true;
        }
    }
    else if(s.gradation){
        if(s.radial){
            double rotation=0;
            if(!s.rotating){const auto delta=point-s.anchor_client;s.radial_radii={std::abs(delta.x()),std::abs(delta.y())};if(modifiers&Qt::ShiftModifier){const auto radius=std::max(s.radial_radii.width(),s.radial_radii.height());s.radial_radii={radius,radius};}}
            else {const float current=float(heading(point-s.anchor_client));double difference=current-s.rotation_base;if(difference>180)difference-=360;if(difference< -180)difference+=360;if(std::abs(difference)>5)s.rotation_latched=false;if(!s.rotation_latched){rotation=current-s.rotation_base;if(s.axis_lock||(modifiers&Qt::ShiftModifier))rotation=std::floor((rotation+22.5)*double(std::bit_cast<float>(0x3cb60b61u)))*45;if(rotation<0)rotation+=360;}}
            const double radians=rotation*std::bit_cast<double>(0x3f91df46a2529d39ull);const auto end=s.local(s.anchor_client+QPointF(std::cos(radians)*s.radial_radii.width(),std::sin(radians)*s.radial_radii.width()));
            admitted(s.gradation->update({coordinate(s.anchor.x()),coordinate(s.anchor.y()),coordinate(end.x()),coordinate(end.y()),float(s.radial_radii.height()/s.radial_radii.width())}));
        }else {if(s.axis_lock||(modifiers&Qt::ShiftModifier))s.tip=s.local(constrain_tool_angle(s.anchor_client,point,-1));admitted(s.gradation->update({coordinate(s.anchor.x()),coordinate(s.anchor.y()),coordinate(s.tip.x()),coordinate(s.tip.y()),1}));}
    }
    else if(s.polyline&&!s.polyline->points().empty()&&(s.axis_lock||(modifiers&Qt::ShiftModifier))){const auto last=s.polyline->points().back();s.tip=s.local(constrain_tool_angle(s.viewport.map(s.origin+QPointF(last.x,last.y)/16),point,-1));}
    else if(s.stamp)admitted(s.stamp->update_sample({coordinate(s.tip.x()/16),coordinate(s.tip.y()/16)},pressure));
    else if(s.shape){
        auto delta=s.tip-s.anchor;const auto& settings=s.shape_settings;
        const auto outline=[&]{
            if(settings.shape_type!=2)return;
            auto fill=settings;fill.create_fill=1;
            const auto geometry=retas::shape_fill_geometry(fill,*s.shape->geometry(),s.owner->data.base.dpi);
            s.shape_outline.clear();s.shape_outline.reserve(geometry.vertices.size());
            for(const auto& p:geometry.vertices)s.shape_outline<<s.origin+QPointF(p.x,p.y)/16;
        };
        if(s.rotating){auto geometry=*s.shape->geometry();const auto vector=s.tip-QPointF(geometry.center_x,geometry.center_y);double angle=std::atan2(vector.y(),vector.x())*180/std::numbers::pi-s.rotation_base;if(settings.angle_lock||(modifiers&Qt::ShiftModifier))angle=std::round(angle/45)*45;geometry.angle_degrees=float(angle);admitted(s.shape->update(geometry));outline();update();return;}
        if(settings.magnet_on)throw std::invalid_argument("形状磁吸需要原版边缘吸附适配");
        if(settings.hv_rate_lock||(modifiers&Qt::ShiftModifier)){
            const double ratio=settings.hv_rate_lock?settings.rate_height/settings.rate_width:1;
            if(!std::isfinite(ratio)||ratio<=0)throw std::invalid_argument("形状比例无效");
            if(std::abs(delta.y())>std::abs(delta.x())*ratio)delta.setX(std::copysign(std::abs(delta.y())/ratio,delta.x()));else delta.setY(std::copysign(std::abs(delta.x())*ratio,delta.y()));
        }
        const auto center=settings.start_center?s.anchor:s.anchor+delta/2;const auto radii=settings.start_center?delta:delta/2;
        admitted(s.shape->update({coordinate(center.x()),coordinate(center.y()),coordinate(std::abs(radii.x())),coordinate(std::abs(radii.y())),0}));outline();
    }
    update();
}
void Canvas::finish_extended(QPointF point,qreal pressure,Qt::KeyboardModifiers modifiers){
    const auto session=extended_gesture_;
#ifdef Q_OS_MACOS
    if(tablet_active_&&!session->tablet_queue_drained&&(session->pen||session->eraser)){
        poll_stylos_pointer(true);
        if(session!=extended_gesture_)return;
        point=session->retained_point;
    }
#endif
    auto& s=*session;s.pointer_down=false;move_extended(point,pressure,modifiers);
    if(s.push){
        if(!s.push->hit()){extended_gesture_.reset();update_drawing_cursor();update();return;}
        std::optional<PreviewCandidate> preview;
        const auto result=s.push->finish(s.push_point(document_point(point)),{},[&](const retas::DocumentData& data){
            preview=prepare_preview_data(document,data,{},QRect(0,0,data.base.width(),data.base.height()),color_check_);
        });
        publish_extended(result.document_damage,result.history_recorded||result.performed,{},preview?&*preview:nullptr);
        return;
    }
    if(s.cleared&&s.attached_generation!=document->attached_temporary_generation())throw std::logic_error("笔画期间临时图层已改变");
    if(s.eraser){
        const auto& stroke=*s.eraser;
        std::optional<PreviewCandidate> preview;
        const auto prepare=[&](const retas::DocumentData& candidate){
            preview=prepare_preview_data(document,candidate,{},QRect(0,0,candidate.base.width(),candidate.base.height()),color_check_);
        };
        const auto result=retas::execute_stylos_vector_eraser(*document,stroke.settings,stroke.samples,stroke.view,stroke.targets,{},prepare);
        auto damage=result.document_damage;
        if(result.storage_changed&&(damage.width<=0||damage.height<=0))
            damage={0,0,document->data.base.width(),document->data.base.height()};
        publish_extended(damage,result.performed||result.storage_changed,result.error,preview?&*preview:nullptr);
        return;
    }
    if(s.pen){
        const auto& pen=*s.pen;
        std::optional<PreviewCandidate> preview;
        const auto prepare=[&](const retas::DocumentData& candidate){
            preview=prepare_preview_data(document,candidate,{},QRect(0,0,candidate.base.width(),candidate.base.height()),color_check_);
        };
        const auto group=pen_history_;
        const bool changed=retas::execute_stylos_pen(*document,pen.settings,pen.color,pen.samples,pen.view,{},prepare,group.get());
        if(group==pen_history_)pen_undo_timer_->start();
        publish_extended({0,0,document->data.base.width(),document->data.base.height()},changed,{},preview?&*preview:nullptr);
        return;
    }
    if(s.polyline||s.airbrush_effect)return;
    if(s.line){if(s.line->stage()==retas::LineCurveToolStage::Control)return;const auto result=s.line->release_endpoint_raw({s.tip.x(),s.tip.y()});if(s.line->finished())publish_extended(result.document_damage,result.performed,result.error);else admitted(result);
    }
    else if(s.gradation){if(s.radial&&!s.rotating&&!(modifiers&Qt::ShiftModifier)){s.rotation_base=float(heading(point-s.anchor_client));s.rotating=true;return;}if(s.radial&&s.rotating)return;const auto result=s.gradation->finish(gradation_tool_settings);publish_extended(result.document_damage,result.performed,result.error);}
    else if(s.stamp){const auto result=s.stamp->finish({coordinate(s.tip.x()/16),coordinate(s.tip.y()/16)});publish_extended(result.document_damage,result.performed,result.error);}
    else if(s.shape){if(s.shape_settings.use_rotate&&!s.rotating){const auto geometry=*s.shape->geometry();s.rotation_base=float(std::atan2(s.tip.y()-geometry.center_y,s.tip.x()-geometry.center_x)*180/std::numbers::pi);s.rotating=true;return;}if(s.rotating)return;const auto result=s.shape->finish();publish_extended(result.document_damage,result.performed,result.error);}
}
bool Canvas::key_extended(int key){
    if(extended_gesture_->airbrush_effect){
        auto& session=*extended_gesture_;
        if(session.owner!=document||session.viewport!=document_to_viewport())throw std::logic_error("手势期间目标或视图已改变");
        if(key==Qt::Key_Escape){admitted(session.airbrush_effect->escape());if(session.airbrush_effect->finished())cancel_extended();else update();return true;}
        if(key==Qt::Key_Return||key==Qt::Key_Enter){PreferenceSettings saved;retas::AirbrushEffectSettings settings;settings.effect_size_mm=saved.value("Tool/AirBrushEffectTool/EffectSizeMm",1.0).toDouble();settings.effect_size_px=saved.value("Tool/AirBrushEffectTool/EffectSizePx",10).toInt();const auto result=session.airbrush_effect->finish(settings,saved.value("PrefInfo/UseMmForTool",0).toBool());publish_extended(result.document_damage,result.performed,result.error);return true;}
    }
    if(key==Qt::Key_Escape){if(extended_gesture_->polyline){admitted(extended_gesture_->polyline->escape());if(extended_gesture_->polyline->finished())cancel_extended();else update();}else cancel_extended();return true;}
    if((key==Qt::Key_Return||key==Qt::Key_Enter)&&extended_gesture_->polyline){const auto result=extended_gesture_->polyline->finish();publish_extended(result.document_damage,result.performed,result.error);return true;}return false;
}
bool Canvas::extended_pointer_down() const {return extended_gesture_&&extended_gesture_->pointer_down;}
bool Canvas::stylos_modal_drag_active() const {
    if(filter_tool_session_&&filter_tool_session_->stylos_drawing_range)
        return filter_tool_session_->pointer_down;
    return extended_pointer_down()&&(extended_gesture_->pen||extended_gesture_->eraser||extended_gesture_->push);
}
void Canvas::cancel_extended(bool restore){if(!extended_gesture_)return;auto s=std::move(extended_gesture_);
    if(s->pen)end_pen_history_group();
    update_drawing_cursor();
    if(s->cleared&&s->owner&&s->attached_generation==s->owner->attached_temporary_generation())
        s->owner->publish_attached_temporary_layers(s->cleared);
    if(s->line)s->line->cancel();if(s->shape)s->shape->cancel();if(s->polyline)s->polyline->cancel();if(s->gradation)s->gradation->cancel();if(s->stamp)s->stamp->cancel();if(s->airbrush_effect)s->airbrush_effect->cancel();if(!restore)return;
    if(s->line_preview&&!s->line_damage.isEmpty())try{refresh_region(s->line_damage);}catch(const std::exception& e){if(error)error(QString::fromUtf8(e.what()));return;}
    update();}
void Canvas::publish_extended(retas::Rect damage,bool performed,const std::string& error_text,PreviewCandidate* prepared){
    const auto owner=extended_gesture_->owner;const bool published=performed||owner->state_generation()!=extended_gesture_->generation;const auto stale_preview=extended_gesture_->line_damage;
    if(extended_gesture_->cleared)
        retas::vector_temporary_detail::publish_if_current(*owner,extended_gesture_->cleared,extended_gesture_->attached_generation);
    extended_gesture_.reset();update_drawing_cursor();
    if(!error_text.empty()){if(!stale_preview.isEmpty())refresh_region(stale_preview);throw std::invalid_argument(error_text);}
    const QPointer<Canvas> alive(this);const auto notify=pixels_changed;const auto notify_changed=changed;const auto report=error;const auto generation=owner->state_generation();
    const auto current=[&]{return alive&&document==owner&&!extended_gesture_&&owner->state_generation()==generation;};
    const auto report_failure=[&](const std::exception& e){if(alive&&report)try{report(QString::fromUtf8(e.what()));}catch(...){}};
    try{
        if(prepared){publish_preview(std::move(*prepared),true);update();}
        else refresh_region({0,0,owner->data.base.width(),owner->data.base.height()});
    }catch(const std::exception& e){report_failure(e);return;}
    if(!current())return;
    if(performed&&notify)try{notify({damage.x,damage.y,damage.width,damage.height});}catch(const std::exception& e){report_failure(e);}
    if(current()&&published&&notify_changed)try{notify_changed();}catch(const std::exception& e){report_failure(e);}
}
std::optional<int> stylos_cursor_diameter(double width,double zoom,bool sync,bool quarter,retas::StylosInputPlatform platform){
    const auto rounded=[platform](double v)->std::optional<int>{
        if(!std::isfinite(v)||v<0||v>INT_MAX/4)return {};
        if(platform==retas::StylosInputPlatform::MacI386)return int(std::round(v));
        return retas::legacy_rt_double_to_int(v);
    };
    const auto base=rounded(width);
    if(!base)return {};
    const auto screen=rounded(sync?double(*base):*base*zoom);
    if(!screen)return {};
    return quarter?std::max(1,*screen/4):*screen;
}
void Canvas::position_drawing_cursor(std::optional<QPoint> position,Qt::KeyboardModifiers modifiers){
    if(drawing_cursor_.position==position&&drawing_cursor_.modifiers==modifiers)return;
    drawing_cursor_.position=position;
    drawing_cursor_.modifiers=modifiers;
    update_drawing_cursor();
}
void Canvas::update_drawing_cursor(bool invalidate){
    auto& cursor=drawing_cursor_;
    const QRect previous=cursor.damage;
    cursor.damage={};
    cursor.diameter=-1;
    const auto finish=[&]{const auto changed=previous.united(cursor.damage);if(invalidate&&!changed.isEmpty())update(changed);};
    const bool held=extended_pointer_down()||(filter_tool_session_&&filter_tool_session_->pointer_down);
    if(!cursor.enabled||!cursor.position||!drawable_rect().contains(*cursor.position)||panning_||space_hand_down_||
       (cursor.hide_on_draw&&held)||!document||!retas::stylos_filter_detail::is_drawing(document->data)){
        finish();return;
    }
    const auto selected=extended_gesture_&&extended_gesture_->eraser?std::string("ERAS"):
                        extended_gesture_&&extended_gesture_->pen?std::string("PEN "):pointer_tool(cursor.modifiers);
    double mm;int px;bool sync=false,quarter=false;
    cursor.square=false;
    if(selected=="ERAS"){
        const auto& e=extended_gesture_&&extended_gesture_->eraser?extended_gesture_->eraser->settings:eraser_tool_settings;
        mm=e.width_mm;px=e.width_px;sync=e.sync_view_scale;cursor.square=e.pattern_raw==0;
        quarter=extended_gesture_&&extended_gesture_->eraser?extended_gesture_->eraser->view.alt:cursor.modifiers.testFlag(Qt::AltModifier);
    }else if(selected=="LPUS"){
        if(!retas::can_stylos_line_push(document->data)){finish();return;}
        mm=2*line_push_settings.area_mm;px=line_push_settings.area_px;
    }else if(selected=="JINT"||selected=="LSMT"||selected=="LVOL"){
        const auto range=filter_tool_range(selected);
        if(range.pen_type!=0||!filter_tool_target_supported(selected)){finish();return;}
        mm=range.pen_width_mm;px=range.pen_width_px;sync=range.sync_view_scale!=0;
    }else if(selected=="PEN "){
        mm=extended_gesture_&&extended_gesture_->pen?extended_gesture_->pen->settings.width_mm:cursor.pen_mm;
        px=extended_gesture_&&extended_gesture_->pen?extended_gesture_->pen->settings.width_px:cursor.pen_px;
    }else{finish();return;}
    // 4717B0 / 782CA0 first obtains an integer document-pixel diameter.
    // The cursor is projected separately from the raw stroke and its pressure.
    const auto& owner=document->data.layers[document->data.current_layer].common;
    const double pixel_width=selected=="LPUS"?2.*px:px;
    const double width=cursor.metric&&mm>0?retas::vector_temporary_detail::raw_millimeters(mm,owner.resolution,stylos_platform):pixel_width;
    auto diameter=stylos_cursor_diameter(width,zoom_,sync,quarter,stylos_platform);
    if(!diameter){finish();return;}
    cursor.diameter=*diameter;
    const int extent=std::max(9,cursor.diameter/2+2);
    const auto at=*cursor.position;
    cursor.damage=QRect(at-QPoint(extent,extent),at+QPoint(extent,extent)).intersected(drawable_rect());
    finish();
}
void Canvas::paint_drawing_cursor(QPainter& painter)const{
    const auto& cursor=drawing_cursor_;
    if(!cursor.position||cursor.diameter<0||cursor.damage.isEmpty())return;
    painter.save();painter.resetTransform();painter.setClipRect(drawable_rect());
    painter.setRenderHint(QPainter::Antialiasing,false);
    painter.setCompositionMode(QPainter::RasterOp_NotDestination);
    painter.setPen(QPen(Qt::black,1));painter.setBrush(Qt::NoBrush);
    const auto p=*cursor.position;const int d=cursor.diameter;
    const QRect box(p.x()-d/2,p.y()-d/2,d,d);
    if(d<=1)painter.drawPoint(p);
    else if(d==2||cursor.square)painter.drawRect(box.adjusted(0,0,-1,-1));
    else painter.drawEllipse(box.adjusted(0,0,-1,-1));
    if(d<=5){
        const QPoint markers[]={p+QPoint(-8,0),p+QPoint(8,0),p+QPoint(0,-8),p+QPoint(0,8)};
        painter.drawPoints(markers,4);
    }
    painter.restore();
}
void Canvas::paint_extended(QPainter& painter){
    if(!extended_gesture_)return;const auto& s=*extended_gesture_;if(s.push||(s.line_preview&&!s.eraser))return;QPen pen(Qt::black,1,Qt::DashLine);pen.setCosmetic(true);painter.setPen(pen);painter.setBrush(Qt::NoBrush);
    const auto point=[&](QPointF p){return s.origin+p/16;};
    if(s.eraser)return;
    if(s.pen)return;
    if(s.airbrush_effect){for(const auto& sample:s.airbrush_effect->samples()){const auto radius=3/std::max(zoom_,0.01);painter.drawRect(QRectF(QPointF(sample.point.x-radius,sample.point.y-radius),QSizeF(radius*2,radius*2)));}}
    else if(s.polyline){QPolygonF polygon;for(const auto p:s.polyline->points())polygon<<point({double(p.x),double(p.y)});polygon<<point(s.tip);painter.drawPolyline(polygon);}
    else if(s.line&&s.line->stage()==retas::LineCurveToolStage::Control){const auto& d=s.line->draft();QPainterPath path(point({d.start.x,d.start.y}));path.quadTo(point({d.control.x,d.control.y}),point({d.end.x,d.end.y}));painter.drawPath(path);}
    else if(s.shape){const auto g=s.shape->geometry();if(g){if(s.shape_settings.shape_type==2){
        painter.drawPolygon(s.shape_outline);return;
    }const QRectF area(s.origin+QPointF(g->center_x-g->radius_x,g->center_y-g->radius_y)/16,QSizeF(g->radius_x/8.0,g->radius_y/8.0));painter.save();painter.translate(area.center());painter.rotate(g->angle_degrees);painter.translate(-area.center());if(s.shape_settings.shape_type==1)painter.drawEllipse(area);else painter.drawRect(area);painter.restore();}}
    else if(s.gradation&&s.radial&&s.gradation->geometry()){const auto g=*s.gradation->geometry();const auto dx=double(g.end_x)-g.start_x,dy=double(g.end_y)-g.start_y,radius=std::hypot(dx,dy)/16;painter.save();painter.translate(point({double(g.start_x),double(g.start_y)}));painter.rotate(std::atan2(dy,dx)*180/std::numbers::pi);painter.drawEllipse(QPointF{},radius,radius*g.minor_ratio);painter.restore();}
    else if(!s.stamp)painter.drawLine(point(s.anchor),point(s.tip));
}
}
