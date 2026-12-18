#include "app.hpp"
#include "eraser_options.hpp"
#include "../../tools/process_geometry.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace retas::studio {
namespace {
ToolPath points_of(const std::vector<ui::Point>& values,const std::vector<double>& pressure) {
    ToolPath result;
    result.reserve(values.size());
    for (std::size_t i=0;i<values.size();++i) {
        auto q=values[i];
        ToolPoint p{q.x,q.y,i<pressure.size()?pressure[i]:1.};
        if(result.empty() || p.x!=result.back().x || p.y!=result.back().y) result.push_back(p);
        else result.back().pressure=std::max(result.back().pressure,p.pressure);
    }
    return result;
}
bool radial_guide(const ProcessSettings& cfg) {
    return cfg.input==Form::Line && (cfg.output==Output::GuideOval || cfg.output==Output::Concentric);
}
ToolPath compass(ToolPoint a,ToolPoint b) {
    const double radius=std::hypot(b.x-a.x,b.y-a.y);
    return {{a.x-radius,a.y-radius},{a.x+radius,a.y+radius}};
}
std::optional<std::pair<std::size_t,std::size_t>> hit_layer(const DocumentData& data,ToolPoint p) {
    auto x=int(std::floor(p.x)),y=int(std::floor(p.y));
    if(x<0 || y<0 || x>=data.base.width() || y>=data.base.height())return {};
    for(std::size_t i=data.layers.size();i-->0;) {
        const auto& l=data.layers[i];
        if(l.opaque || !l.common.flags[1] || !l.common.opacity || !l.appearance.visible())continue;
        const auto dx=std::int64_t(x)-l.common.x,dy=std::int64_t(y)-l.common.y;
        if(dx<0 || dy<0 || dx>=l.common.width || dy>=l.common.height)continue;
        const int lx=int(dx),ly=int(dy);
        if(!l.appearance.coverage(lx,ly))continue;
        for(std::size_t j=l.planes.size();j-->0;) {
            const auto& plane=l.planes[j];
            if(plane.opaque || !plane.common.flags[1] || !plane.common.opacity)continue;
            if(plane.raster && plane.raster->can_edit() && plane.raster->resolution==l.common.resolution) {
                if(plane.raster->pixel(lx,ly).a)return {{i,j}};
                continue;
            }
            // Keep the complete owner graph and its ordering. Suppressing
            // siblings never renumbers native vertex or stroke references.
            DocumentData view;
            view.base=data.base;view.dga=data.dga;view.current_layer=0;view.layers.push_back(l);
            auto& item=view.layers.front();item.current_plane=int(j);
            for(std::size_t n=0;n<l.planes.size();++n)if(n!=j)item.planes[n].common.flags[1]=0;
            if(PreviewScene(view).render_layers({x,y,1,1}).pixel(x,y).a)return {{i,j}};
        }
    }
    return {};
}
} // namespace

void App::move_under_pointer(ui::Point p) {
    if(!project.active_id() || !project.editable())return;
    const auto& data=project.active().document->data;
    auto hit=hit_layer(data,{p.x,p.y});
    if(!hit)return;
    auto& l=data.layers.at(hit->first);
    if(l.common.flags[0] || l.planes.at(hit->second).common.flags[0])return;
    project.select_plane(hit->first,hit->second);
    rebuild=true;
}
bool App::shape_input(Tool t) const {
    if(!follows_trace(t))return false;
    const auto* source=keys.slot(contact_subtool.empty()?keys.current(t):contact_subtool);
    return source && source->target()==t && source->options.process.input!=Form::Brush;
}
void App::process_trace(ToolPath path,Tool t,const ProcessSettings& cfg) {
    if(path.empty())return;
    auto brush=options;
    keys.contact(contact_subtool,brush);
    brush.tablet=helper_device==ui::Device::Pen || helper_device==ui::Device::Eraser;
    brush.touch=helper_device==ui::Device::Touch;
    if(brush.tablet && (t==Tool::Ink || t==Tool::Mix))
        brush.pressure_response=std::make_shared<const brush::PressureCurve>(
            preferences_.response(contact_tablet.vendor,false,contact_tablet.product));
    brush.process=cfg;
    brush.paint_mask=painting_mask(t);
    brush.tool=t;
    brush.view_scale=paper.w/project.active().document->data.base.width();
    brush.secondary_color=pack_ink(ink_colors[1-ink_index]);
    if((t==Tool::Ink && brush.ink_style && brush.ink_style->snap) || t==Tool::Pen ||
       t==Tool::Brush || t==Tool::Pencil || t==Tool::Dot || t==Tool::Eraser) {
        if(auto it=guides.find(project.active_id());it!=guides.end() && it->second.enabled) {
            if(it->second.kind==Output::Symmetry)brush.guide=std::make_shared<const SnapGuide>(it->second);
            else {
                const auto start=path.front();
                for(auto& q:path)q=it->second.project(q,start);
            }
        }
    }
    if(t==Tool::Clone) {
        const auto id=project.active_id();
        if(!clone_origins.contains(id)) {
            clone_origins[id]=path.front();clone_anchors.erase(id);
            message(tr("studioTools.stampReady"));rebuild=true;
            return;
        }
        auto pos=clone_origins.at(id);
        if(cfg.output==Output::Clone) {
            auto anchor=clone_anchors.try_emplace(id,path.front()).first->second;
            pos.x+=path.front().x-anchor.x;pos.y+=path.front().y-anchor.y;
        }
        brush.process.src_x=pos.x;
        brush.process.src_y=pos.y;
    }
    if(t==Tool::Mix)if(auto* slot=keys.slot(contact_subtool))brush.ink_title=slot->title;
    if(t==Tool::Pen || t==Tool::Brush || t==Tool::Ink || t==Tool::Pencil) {
        auto* binding=keys.slot(contact_subtool);
        double opacity=binding && !binding->route.empty()?cfg.opacity*.01:ink_opacity;
        brush.color=(brush.color&0x0000ffffffffffffULL)|(std::uint64_t(std::round(opacity*65535))<<48);
    }
    if(t==Tool::Pen) {
        brush.pen.sampling=false;
        brush.pen.magnet=false;
    }
    apply_eraser_tip(keys,brush);
    auto sample=[](ToolPoint p){return VectorBrushStrokeSample{{p.x,p.y},p.pressure};};
    auto label=t==Tool::Ink?brush.ink_title:tool_name(t);
    auto pose=[&](std::size_t i){return path_pose(helper_axes,cfg.input,i,path.size());};
    auto job=strokes.begin(project,brush,sample(path.front()),pose(0),label,window->waker());
    for(std::size_t n=1;n+1<path.size();++n)job->feed(sample(path[n]),pose(n));
    job->end(sample(path.back()),pose(path.size()-1));
    submitted_packets=std::max<std::size_t>(2,path.size());
    computed_packets=0;stamp_tiles=fixed_spans=moving_spans=0;stamp_ms=inbox_ms=0;
    gesture=std::move(job);
}

bool App::process_helper(Document& doc,Tool tool) {
    ToolPath points;
    if(point_path) {
        // Cubic controls can coincide with their endpoints. Removing such a
        // duplicate changes the specified curve into a different gesture.
        for(std::size_t i=0;i<helper.size();++i)
            points.push_back({helper[i].x,helper[i].y,helper_pressure[i]});
    } else points=points_of(helper,helper_pressure);
    if(points.empty())return false;
    const auto settings=process_for(tool);
    if(follows_trace(tool)) {
        auto paths=construct_paths(points,settings);
        if(paths.empty() || paths.front().empty())return false;
        process_trace(std::move(paths.front()),tool,settings);
        return bool(gesture);
    }
    if (tool==Tool::Ruler) {
        if(points.size()<2)return false;
        if(radial_guide(settings)) {
            points=compass(points.front(),points.back());
        } else if(settings.output==Output::GuideCurve || settings.output==Output::GuidePath)
            points=construct_paths(points,settings).front();
        else if(settings.output!=Output::GuidePath)
            points={points.front(),points.back()};
        if(settings.output==Output::Guide){
            auto a=points.front(),b=points.back();
            if(std::abs(b.x-a.x)>std::abs(b.y-a.y))points.back().y=a.y;
            else points.back().x=a.x;
        }
        guides[project.active_id()]={settings.output,std::move(points),std::max(2u,settings.copies),true};
        return false;
    }
    if (tool==Tool::LayerPick) {
        if(settings.input==Form::Box || settings.input==Form::Ellipse) {
            pick_area(points.front(),points.back(),settings.input);
            return false;
        }
        if (auto hit=hit_layer(doc.data,points.back())) {
            project.select_plane(hit->first,hit->second);
            message(plane_title(hit->first,hit->second));
            resolve_tool();
        }
        return false;
    }
    auto edit=options;
    edit.tool=tool;
    edit.process=settings;
    if((tool==Tool::FillRegion || tool==Tool::SelectRegion) && settings.all_layers &&
       settings.source==FillSource::Selected) {
        // Take the same snapshot of visible checks as transform and liquify.
        // The filter itself decides whether a locked source can contribute.
        edit.targets=std::make_shared<const ArtTargets>(checked_art().empty()?ArtTargets{}:
            selected_art(doc.data,checked_art(),ArtUse::Clipboard));
    }
    if (transparent_ink)edit.color=0x0000ffffffffffffull;
    edit.secondary_color=pack_ink(ink_colors[1-ink_index]);
    edit.range_bounds={int(std::floor(points.front().x)),int(std::floor(points.front().y)),1,1};
    if(tool==Tool::Redraw && settings.input!=Form::Brush)points=construct_paths(points,settings).front();
    edit.input_path=std::make_shared<const ToolPath>(std::move(points));
    queue_filter(std::move(edit),tool_name(tool));
    return true;
}

void App::snap_packet(VectorBrushStrokeSample& s,bool down) const {
    auto it=guides.find(project.active_id());
    if (it==guides.end() || !it->second.enabled) return;
    ToolPoint p{s.client.x,s.client.y,s.pressure};
    auto q=it->second.project(p,down?p:guide_start.value_or(p));
    s.client={q.x,q.y};
}

void App::paint_guide(ui::Painter& p) {
    if(motion || !project.active_id() || project.blank() || paper.empty())return;
    const auto& page=project.active().document->data.base;
    const auto zoom=paper.w/page.width();
    auto screen=[&](ToolPoint q){return paper_transform.map({paper.x+float(q.x)*zoom,paper.y+float(q.y)*zoom});};
    auto cross=[&](ToolPoint q,ui::Color c) {
        auto v=screen(q);
        p.line({v.x-7,v.y},{v.x+7,v.y},c,1.5f);p.line({v.x,v.y-7},{v.x,v.y+7},c,1.5f);
    };
    auto outline=[&](std::span<const ToolPoint> path,ui::Color c,float width) {
        for(std::size_t i=1;i<path.size();++i)p.line(screen(path[i-1]),screen(path[i]),c,width);
    };
    if(auto it=guides.find(project.active_id());it!=guides.end() && it->second.points.size()>=2) {
        auto& ruler=it->second;
        const auto c=ui::Color::rgb(0x9357ea,ruler.enabled?.8f:.32f);
        const auto a=ruler.points.front(),b=ruler.points.back();
        if(ruler.kind==Output::GuideOval || ruler.kind==Output::Concentric) {
            ProcessSettings cfg;cfg.input=Form::Ellipse;
            for(auto& path:construct_paths(ruler.points,cfg))outline(path,c,1.3f);
        } else if(ruler.kind==Output::GuidePath || ruler.kind==Output::GuideCurve)outline(ruler.points,c,1.4f);
        else {
            const auto angle=std::atan2(b.y-a.y,b.x-a.x);
            const double len=std::hypot(page.width(),page.height())*2;
            auto axis=[&](double angle) {
                double dx=len*std::cos(angle),dy=len*std::sin(angle);
                p.line(screen({a.x-dx,a.y-dy}),screen({a.x+dx,a.y+dy}),c,1.3f);
            };
            axis(angle);
            if(ruler.kind==Output::Symmetry)
                for(unsigned i=1;i<ruler.divisions;++i)axis(angle+std::numbers::pi*i/ruler.divisions);
        }
        cross(a,c);cross(b,c);
    }
    if(keys.target(options.tool)==Tool::Clone)
        if(auto at=clone_origins.find(project.active_id());at!=clone_origins.end())cross(at->second,ui::Color::rgb(0xf36924));
    if((effective_tool<Tool::Mix && !shape_input(effective_tool)) || helper.empty())return;
    auto cfg=process_for(effective_tool);
    const bool brush=cfg.input==Form::Brush;
    auto path=points_of(helper,helper_pressure);
    if(path.empty())return;
    auto c=ui::Color::rgb(effective_tool==Tool::Ruler?0x9357ea:0x3478d9,.82f);
    if(brush && (effective_tool==Tool::SelectRegion || effective_tool==Tool::FillRegion ||
                  effective_tool==Tool::Redraw)) {
        outline(path,ui::Color::rgb(0x3478d9,.22f),std::max(1.f,cfg.diameter*zoom));
        c.a=.65f;
    }
    if(radial_guide(cfg)) {
        auto ring=cfg;
        ring.input=Form::Ellipse;
        for(const auto& edge:construct_paths(compass(path.front(),path.back()),ring))outline(edge,c,1.3f);
    }
    for(const auto& curve:construct_paths(path,cfg,16384))outline(curve,c,1.3f);
    if(cfg.input==Form::Line || curve_input(cfg.input)) {
        cross(path.front(),c);cross(path.back(),c);
    }
}
} // namespace retas::studio
