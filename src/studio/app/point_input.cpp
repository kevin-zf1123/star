#include "app.hpp"
#include "../../tools/process_geometry.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace retas::studio {
namespace {
using P=ui::Point;
double distance(ToolPoint a,ToolPoint b){return std::hypot(a.x-b.x,a.y-b.y);}
constexpr auto max_points=65536u;
} // namespace

// Anchors live in document space. The path is only an input to the selected
// operation. None of the construction lines are inserted into the drawing.
struct App::PointPath {
    DrawingKey owner;
    std::uint64_t serial{},selection{},layer{},plane{};
    std::string slot;
    Tool tool{};
    ProcessSettings cfg;
    ToolPath anchors;
    std::vector<PenAxes> axes;
    PenAxes peak_pose{};
    ToolPoint tip{},down{};
    double peak{};
    bool first{},hover{},repeated{},closing{};
    ui::Device last_device{};
    Clock::time_point last_tap{};
    bool curve()const {return curve_input(cfg.input);}
    bool cubic()const {return cfg.input==Form::Cubic;}
    bool enclosed()const {
        return !curve() && (tool==Tool::SelectRegion || tool==Tool::FillRegion ||
            cfg.output==Output::Frame || cfg.output==Output::Balloon);
    }
    bool can_finish()const{return anchors.size()>=(enclosed()?3u:2u);}
    bool can_close()const{return !curve() && anchors.size()>=3 && !enclosed();}
    ToolPath path(bool preview,bool close) const {
        auto pts=anchors;
        if(preview && hover && !repeated) {
            if(curve() && pts.size()>=2)pts.push_back(tip);
            else if(!pts.empty() && distance(pts.back(),tip)>0)pts.push_back(tip);
        }
        if(!curve()) {
            if(close && pts.size()>=3 && distance(pts.front(),pts.back())>0)pts.push_back(pts.front());
            return pts;
        }
        // The first two contacts define the chord. The subsequent contacts
        // are the control points, in the order traversed along the path.
        if(pts.size()<3)return pts;
        if(cubic() && pts.size()==3) {
            // Degree elevation keeps a single specified control quadratic.
            auto mix=[](ToolPoint a,ToolPoint b) {
                return ToolPoint{(a.x+2*b.x)/3,(a.y+2*b.y)/3,(a.pressure+2*b.pressure)/3};
            };
            return {pts[0],mix(pts[0],pts[2]),mix(pts[1],pts[2]),pts[1]};
        }
        if(cubic())return {pts[0],pts[2],pts[3],pts[1]};
        return {pts[0],pts[2],pts[1]};
    }
};
bool App::point_current() const {
    if(!point_path || point_path->serial!=project_serial || !project.active_id() ||
       point_path->owner.id!=project.active_id() || !project.current(point_path->owner) ||
       project.blank() || !project.editable())return false;
    const auto& q=*point_path;
    const auto& doc=*project.active().document;
    const auto* plane=doc.data.active_plane();
    if(!plane || doc.region_selection_generation()!=q.selection ||
       doc.data.layers.at(doc.data.current_layer).common.runtime_identity!=q.layer ||
       plane->common.runtime_identity!=q.plane)return false;
    if(q.slot.empty())return (q.tool==Tool::Polyline || q.tool==Tool::Curve) && keys.current(q.tool).empty();
    auto* s=keys.slot(q.slot);
    return s && s->target()==q.tool && s->options.process.input==q.cfg.input &&
           s->options.process.output==q.cfg.output && s->options.process.point_input && supports(*s);
}
void App::hover_points(P pos) {
    if(!point_current() || helper_drag)return;
    auto& q=*point_path;
    q.tip={pos.x,pos.y,1};
    q.hover=true;
    q.repeated=false;
    scene().invalidate(Canvas);
}
bool App::point_input(const ui::Event& e,P pos,bool tablet) {
    using enum ui::Input;
    if(correction)return false;
    if(e.type!=Down && !point_path)return false;
    if(e.type==Down) {
        const auto tool=effective_tool;
        auto id=std::string(contact_subtool.empty()?keys.current(tool):std::string_view(contact_subtool));
        auto* slot=keys.slot(id);
        auto* desc=slot?slot->output():native_output(tool);
        if(point_path && (!point_current() || id!=point_path->slot || point_path->tool!=tool)) {
            cancel_helpers();
            rebuild=true;
        }
        if(!desc || desc->tool!=tool || view_operation(desc->output))return false;
        auto input=slot?slot->options.process.input:desc->input;
        if(!placed_gesture(tool,input) || (slot && !slot->options.process.point_input))return false;
        if(!point_path) {
            if(tool!=Tool::Polyline && tool!=Tool::Curve && !shape_input(tool) && tool<Tool::Mix)return false;
            auto& doc=*project.active().document;
            auto* plane=doc.data.active_plane();
            if(!plane)return false;
            cancel_helpers();
            auto& q=*(point_path=std::make_shared<PointPath>());
            q.owner=project.key(project.active_id());
            q.serial=project_serial;
            q.selection=doc.region_selection_generation();
            q.layer=doc.data.layers.at(doc.data.current_layer).common.runtime_identity;
            q.plane=plane->common.runtime_identity;
            q.tool=tool;
            q.slot=std::move(id);
            q.cfg=slot?process_for(tool):ProcessSettings::from(*desc);
        }
    }
    if(!point_path)return false;
    if(!point_current()) {
        cancel_helpers();rebuild=true;
        message(tr("drawing_tools.the_drawing_changed_operation_canceled"));
        return true;
    }
    if(e.type!=Down && e.type!=Up && e.type!=Move)return true;
    auto& q=*point_path;
    const auto zoom=paper.w/project.active().document->data.base.width();
    auto force=tablet?tablet_pressure(e):1.;
    ToolPoint v{pos.x,pos.y,force};
    if(e.type==Down) {
        q.first=q.anchors.empty();
        q.down=v;q.peak=force;
        q.peak_pose={e.tilt_x,e.tilt_y,e.rotation,e.time_ns};
        q.repeated=q.closing=false;
        if(!q.first && !q.curve()) {
            const bool near_last=distance(v,q.anchors.back())*zoom<=ui::TapOptions{}.travel;
            const bool twice=e.clicks>=2 || (q.last_device==e.device && Clock::now()-q.last_tap<ui::TapOptions{}.duration);
            q.repeated=twice && near_last && q.can_finish();
            q.closing=q.anchors.size()>=3 && distance(v,q.anchors.front())*zoom<=ui::TapOptions{}.travel;
        }
        if(q.first) {
            helper_device=e.device;
            q.anchors.push_back(v);
            q.axes.push_back(q.peak_pose);
        }
        helper_drag=true;
    }
    if(!helper_drag)return true;
    if(force>q.peak || (force==q.peak && e.type==Move)) {
        q.peak=force;
        q.peak_pose={e.tilt_x,e.tilt_y,e.rotation,e.time_ns};
    }
    if((!q.curve() || q.anchors.size()==1) && !q.closing && !q.repeated &&
       (contact_modifiers(e.modifiers)&keys.shift_ink_mask)) {
        auto a=q.anchors.back();
        auto r=distance(a,v);
        auto step=std::numbers::pi/4.;
        auto angle=std::round(std::atan2(v.y-a.y,v.x-a.x)/step)*step;
        v.x=a.x+r*std::cos(angle);v.y=a.y+r*std::sin(angle);
    }
    if(q.closing)v=q.anchors.front();
    q.tip=v;q.hover=true;
    scene().invalidate(Canvas);
    if(e.type!=Up)return true;
    helper_drag=false;
    q.hover=false;
    q.last_device=e.device;q.last_tap=Clock::now();
    const bool moved=distance(q.down,v)*zoom>=3.;
    if(q.first && (!moved || !q.anchors.front().pressure)) {
        q.anchors.front().pressure=q.peak>0?q.peak:1.;
        const auto start=q.axes.front().time_ns;
        q.axes.front()=q.peak_pose;q.axes.front().time_ns=start;
    }
    if(q.repeated || q.closing) {
        finish_points(q.closing);
        return true;
    }
    if((!q.first || moved) && (distance(q.anchors.back(),v)>0 || (q.curve() && q.anchors.size()>=2))) {
        v.pressure=q.peak>0?q.peak:1.;
        q.anchors.push_back(v);
        q.axes.push_back(q.peak_pose);
    }
    if((q.curve() && q.anchors.size()>=(q.cubic()?4u:3u)) || q.anchors.size()>=max_points)
        finish_points(false);
    else rebuild=true;
    return true;
}
void App::back_point() {
    if(!point_path || helper_drag)return;
    auto& q=*point_path;
    if(!point_current() || q.anchors.size()<=1)cancel_helpers();
    else {
        q.anchors.pop_back();q.axes.pop_back();
        q.last_tap={};q.hover=false;q.closing=false;q.repeated=false;
    }
    if(scene().contains(Canvas))scene().invalidate(Canvas);
    rebuild=true;
}
void App::finish_points(bool close) {
    if(!point_path || helper_drag || gesture || dragging)return;
    if(!point_current()) {
        cancel_helpers();rebuild=true;
        message(tr("drawing_tools.the_drawing_changed_operation_canceled"));
        return;
    }
    auto& q=*point_path;
    if(!q.can_finish())return;
    auto path=q.path(false,close && q.can_close());
    auto& doc=*project.active().document;
    helper.clear();helper_pressure.clear();
    for(auto pt:path) {
        helper.push_back({float(pt.x),float(pt.y)});
        helper_pressure.push_back(pt.pressure);
    }
    helper_axes=q.axes;
    if(q.curve() && helper_axes.size()>2) {
        // The end point is placed before its control handles. Interpolate the
        // input axes in the same order as the geometry passed to the brush.
        std::rotate(helper_axes.begin()+1,helper_axes.begin()+2,helper_axes.end());
        if(q.cubic() && helper_axes.size()==3) {
            // The elevated single control represents a quadratic pose as well.
            auto a=helper_axes.front(),c=helper_axes[1],b=helper_axes.back();
            auto elevate=[](PenAxes x,PenAxes y) {
                return path_pose(std::array{x,y},Form::Line,2,4);
            };
            helper_axes={a,elevate(a,c),elevate(b,c),b};
        }
    }
    effective_tool=q.tool;
    contact_subtool=q.slot;
    helper_owner=q.owner;
    bool queued=false;
    try {
        if(q.tool==Tool::Polyline || q.tool==Tool::Curve) {
            queue_figure(doc,q.tool,helper);
            queued=bool(gesture);
        } else queued=process_helper(doc,q.tool);
    } catch(...) {
        cancel_helpers();rebuild=true;throw;
    }
    cancel_helpers();
    rebuild=true;
    if(!queued)refresh();
}
void App::paint_points(ui::Painter& p) {
    if(!point_current() || point_path->anchors.empty())return;
    const auto& q=*point_path;
    const double scale=paper.w/project.active().document->data.base.width();
    auto screen=[&](ToolPoint t) {
        return paper_transform.map({float(paper.x+scale*t.x),float(paper.y+scale*t.y)});
    };
    const auto blue=ui::Color::rgb(0x286ed5),orange=ui::Color::rgb(0xef8330);
    auto points=q.path(true,q.closing);
    auto path=points;
    if(q.curve() && points.size()>=3) {
        auto cfg=q.cfg;
        cfg.output=q.cubic()?Output::Bezier:Output::Outline;
        auto curves=construct_paths(points,cfg);
        if(!curves.empty())path=std::move(curves.front());
        p.line(screen(points[0]),screen(points[1]),orange,1.2f);
        p.line(screen(points.back()),screen(points[points.size()-2]),orange,1.2f);
    }
    if(points.size()>1 && (q.cfg.output==Output::Focus || q.cfg.output==Output::Speed ||
                           q.cfg.output==Output::Divide)) {
        const auto color=ui::Color::rgb(0x286ed5,.45f);
        for(const auto& copy:construct_paths(points,q.cfg,16384))
            for(std::size_t i=1;i<copy.size();++i)p.line(screen(copy[i-1]),screen(copy[i]),color,1.2f);
    }
    for(std::size_t i=1;i<path.size();++i)p.line(screen(path[i-1]),screen(path[i]),blue,1.55f);
    if(q.enclosed() && path.size()>=3)
        p.line(screen(path.back()),screen(path.front()),ui::Color::rgb(0x286ed5,.55f),1.2f);
    auto dot=[&](ToolPoint v,bool control,bool first) {
        auto loc=screen(v);float r=first?6.f:4.5f;
        p.box({loc.x-r,loc.y-r,2*r,2*r},ui::Color::rgb(0xffffff),control?2:r,control?orange:blue,2);
    };
    for(std::size_t i=0;i<q.anchors.size();++i)dot(q.anchors[i],q.curve() && i>=2,!i);
    if(q.hover)dot(q.tip,q.curve() && q.anchors.size()>=2,false);
}
void App::path_controls(ui::Rect b) {
    if(!point_path || b.w<135 || b.h<82 || helper_drag)return;
    auto& q=*point_path;
    const bool close=q.can_close() && b.w>=286;
    const float full=std::min(b.w-10,close?362.f:306.f),left=(b.w-full)/2;
    const auto top=b.h-50;
    auto fraction=full/(close?4:3);
    auto place=[&](int n){return ui::Rect{left+n*fraction,top,fraction-4,38};};
    auto note=q.curve()?(q.anchors.size()==1?"pointEntry.end":
              q.anchors.size()==2?(q.cubic()?"pointEntry.first":"pointEntry.bend"):"pointEntry.last"):
              q.enclosed()?"pointEntry.area":"pointEntry.line";
    if(b.h>=127) {
        ui::Widget hint{25982,Canvas,ui::Kind::Canvas,{left,top-31,full-4,27}};
        hint.paint=[text=tr(note)](auto& p,auto r) {
            p.box(r,ui::Color::rgb(0x172332,.87f),7);
            p.text(r,text,ui::Color::rgb(0xf4f7ff),12,ui::Align::Center);
        };
        hint.hit_test=[](auto,auto){return false;};
        put(std::move(hint));
    }
    button(25983,Canvas,place(0),tr("dialogs.cancel"),[this]{cancel_helpers();rebuild=true;});
    button(25984,Canvas,place(1),tr("correction.back"),[this]{back_point();});
    if(close)button(25985,Canvas,place(2),tr("pointEntry.link"),[this]{finish_points(true);});
    button(25986,Canvas,place(close?3:2),tr(q.enclosed()?"correction.finish":"pointEntry.finish"),
           [this]{finish_points(false);},true,q.can_finish());
}
} // namespace retas::studio
