#include "brush/reference.hpp"
#include "gradient.hpp"
#include "retas/layer_plane.hpp"
#include "solid_runs.hpp"
#include "process_geometry.hpp"
#include "process_area.hpp"
#include "closed_fill.hpp"
#include "../canvas/layer_composite.hpp"
#include "../canvas/stroke_projection.hpp"
#include "../canvas/process.hpp"
#include "retas/mask_geometry.hpp"
#include "retas/operations.hpp"
#include "retas/preview.hpp"
#include <algorithm>
#include <cmath>

namespace retas::studio {
namespace {
void check(std::stop_token stop) {
    if(stop.stop_requested()) throw std::runtime_error("fill.cancelled");
}
Pixel unpack(std::uint64_t value) {
    return {std::uint16_t(value),std::uint16_t(value>>16),std::uint16_t(value>>32),std::uint16_t(value>>48)};
}
std::uint16_t unit(float f) {
    return std::uint16_t(std::lround(std::clamp(f,0.f,1.f)*65535.f));
}
struct Field {
    Document& doc;
    const StrokeOptions& options;
    const ProcessSettings& cfg;
    const Layer& layer;
    int x0,y0,w,h;
    bool selecting;
    ClosedArea coverage;
    bool shared{};
    const PreviewScene* prepared{};
    std::shared_ptr<const brush::ReferenceTiles> centers;
    std::optional<PreviewImage> source;
    std::vector<ToolPoint> points;
    BinaryMask mask;
    Field(Document& d,const StrokeOptions& o,const Layer& l,bool selection,int x,int y,int width,int height,
          const PreviewScene* scene)
      : doc(d),options(o),cfg(o.process),layer(l),x0(x),y0(y),w(width),h(height),selecting(selection),
        prepared(scene),points(*o.input_path),mask(width,height) {
        check(o.cancellation);
        for (auto& p:points) {
            p.x-=x0;
            p.y-=y0;
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.pressure) ||
                std::abs(p.x)>INT_MAX/2 || std::abs(p.y)>INT_MAX/2) throw std::invalid_argument("fill.invalid");
        }
        shared=cfg.all_layers || (selection && !d.data.active_plane()->raster);
        if(shared && cfg.area!=AreaRule::Enclosed && (cfg.input==Form::Flood || contours(cfg.output) ||
                cfg.area==AreaRule::Particles || cfg.output==Output::Magnetic))prepare({0,0,w,h});
    }
    void prepare(Rect bounds) {
        auto view=doc.data;
        bool found=false,unchanged=prepared!=nullptr;
        auto& edit=view.layers.at(view.current_layer);
        for(std::size_t i=0;i<view.layers.size();++i) {
            auto& item=view.layers[i];
            bool current=&item==&edit;
            const std::vector<std::size_t>* children=nullptr;
            bool include=current;
            if(cfg.all_layers) {
                switch(cfg.source) {
                case FillSource::All:include=true;break;
                case FillSource::References:include=item.appearance.reference;break;
                case FillSource::Selected:
                    if(options.targets) {
                        auto row=options.targets->find(i);
                        include=row!=options.targets->end();
                        if(include)children=&row->second;
                    } else include=item.common.flags[2];
                    break;
                case FillSource::Group:include=item.appearance.group==edit.appearance.group;break;
                }
                if(current)include=!cfg.omit_self;
                if(cfg.omit_locked && item.common.flags[0])include=false;
                if(cfg.omit_draft && (item.appearance.draft || item.family==0x10000400))include=false;
                if(cfg.omit_paper && (item.family==0x40004000 || item.family==0x40001000 ||
                     item.family==0x40008000 || item.family==0x40010000 || item.family==0x40020000))include=false;
                for(std::size_t j=0;j<item.planes.size();++j) {
                    auto& plane=item.planes[j];
                    if((children && std::ranges::find(*children,j)==children->end()) ||
                       (cfg.omit_text && plane.family==0x40000004) ||
                       (cfg.omit_locked && plane.common.flags[0])) {
                        if(item.common.flags[1] && plane.common.flags[1])unchanged=false;
                        plane.common.flags[1]=0;
                    }
                }
            }
            if(!include && item.common.flags[1]) {
                unchanged=false;
                item.common.flags[1]=0;
            }
            found|=item.common.flags[1] && item.appearance.visible() &&
                   std::ranges::any_of(item.planes,[](auto& p){return p.common.flags[1];});
        }
        if(!found && cfg.all_layers && cfg.source!=FillSource::All)throw std::invalid_argument("studioTools.noSource");
        if(cfg.centerline && found) {
            brush::Style shape;
            shape.reference_center=true;
            centers=brush::capture_references(view,shape,true);
            return;
        }
        auto clipped=[](int at,int pos,int page){return int(std::clamp<std::int64_t>(std::int64_t(at)+pos,0,page));};
        int left=clipped(x0,bounds.x,view.base.width()),top=clipped(y0,bounds.y,view.base.height());
        int right=clipped(x0,bounds.x+bounds.width,view.base.width()),bottom=clipped(y0,bounds.y+bounds.height,view.base.height());
        if(left<right && top<bottom) {
            PreviewOptions display;display.drawing_vector_antialias=true;
            const Rect area{left,top,right-left,bottom-top};
            if(unchanged)source=prepared->render_layers(area);
            else if(prepared)source=StrokeProjection::reference(*prepared,doc.data,view,area,options.cancellation);
            else source=PreviewScene(view,nullptr,{},display).render_layers(area);
        }
    }
    bool inside(int x,int y) const {return x>=0 && y>=0 && x<w && y<h;}
    bool permits(int x,int y)const {
        return selecting || !doc.region_selection.active() || doc.region_selection.contains_document(x+x0,y+y0);
    }
    Pixel sample(int x,int y) const {
        if (!inside(x,y))return {};
        if(centers)return centers->pixel(x+x0,y+y0);
        if(shared)return source?canvas::straight_color(source->pixel(x+x0,y+y0)):Pixel{};
        const auto& r=doc.data.active_plane()->raster;
        x+=x0-layer.common.x;y+=y0-layer.common.y;
        if(!r || !r->contains(x,y))return {};
        auto p=r->pixel(x,y);
        return p.a?p:Pixel{};
    }
    void enclose() {
        auto box=mask.extent({0,0,w,h});
        if(box.width<=0 || box.height<=0)return;
        if(shared)prepare(box);
        Rect page{-x0,-y0,doc.data.base.width(),doc.data.base.height()};
        coverage=solve_closed_area(box,page,cfg,[&](int x,int y){return mask.test(x,y)&&permits(x,y);},
                  [&](int x,int y){return sample(x,y);},options.cancellation);
        for(int y=box.y;y<box.y+box.height;++y)
            for(int x=box.x;x<box.x+box.width;++x)mask.set(x,y,coverage.at(x,y)>=(selecting?128:1));
    }
    static unsigned difference(Pixel a,Pixel b) {
        return unsigned(std::max({std::abs(a.r-b.r),std::abs(a.g-b.g),std::abs(a.b-b.b),std::abs(a.a-b.a)}));
    }
    // Discover and mark a complete horizontal span before enqueuing it.
    // Each run can be enqueued only once, even at diagonal joins. A small
    // seed region never needs three full-canvas floating-point planes.
    void connected(int sx,int sy,Pixel match,unsigned tolerance) {
        struct Span {int y,left,right;};
        std::vector<Span> pending;
        const auto& raster=doc.data.active_plane()->raster;
        const bool simple=!shared && raster && raster->depth==32 && raster->can_edit() &&
                          x0==layer.common.x && y0==layer.common.y && w==raster->width && h==raster->height;
        const bool selected=!selecting && doc.region_selection.active();
        solid_runs::Read input;
        auto open=[&](int x,int y) {
            if(mask.test(x,y) || (selected && !permits(x,y)))return false;
            Pixel p;
            if(simple) {
                p=input.sample(*raster,x,y);
                if(!p.a)p=Pixel{};
            } else p=sample(x,y);
            return (p.a<=tolerance && match.a<=tolerance) || difference(p,match)<=tolerance;
        };
        auto enter=[&](int x,int y) {
            int left=x,right=x+1;
            while(left>0 && open(left-1,y))--left;
            while(right<w && open(right,y))++right;
            for(auto k=left;k<right;++k)mask.set(k,y);
            pending.push_back({y,left,right});
            return right;
        };
        enter(sx,sy);
        while(!pending.empty()) {
            check(options.cancellation);
            auto [y,left,right]=pending.back();
            pending.pop_back();
            if(cfg.diagonal) {left=std::max(0,left-1);right=std::min(w,right+1);}
            for(int v:{y-1,y+1})if(v>=0 && v<h) {
                for(int x=left;x<right;)
                    x=open(x,v)?enter(x,v):x+1;
            }
        }
    }
    void flood() {
        const int sx=int(std::floor(points.front().x)),sy=int(std::floor(points.front().y));
        if(!inside(sx,sy) || !permits(sx,sy))return;
        auto match=sample(sx,sy);
        const auto t=std::min(255u,cfg.tolerance)*257;
        if(cfg.contiguous && !cfg.gap && !cfg.grow)return connected(sx,sy,match,t);
        const auto count=std::size_t(w)*h;
        std::vector<float> walls(count),seeds(count),out(count);
        for(int y=0;y<h;++y) {
            check(options.cancellation);
            for(int x=0;x<w;++x) {
                const auto i=std::size_t(y)*w+x;
                auto p=sample(x,y);
                walls[i]=!permits(x,y) || (!(p.a<=t && match.a<=t) && difference(p,match)>t);
            }
        }
        const auto at=std::size_t(sy)*w+sx;
        seeds[at]=1;
        if(cfg.contiguous) {
            if(cfg.gap) {
                canvas::bridge_gaps(walls,out,w,h,cfg.gap,options.cancellation);
                walls.swap(out);
                walls[at]=0;
            }
            canvas::flood(seeds,walls,out,w,h,cfg.diagonal,options.cancellation);
        } else for(std::size_t i=0;i<count;++i)out[i]=!walls[i];
        if(cfg.grow) {
            if(cfg.grow>0 && cfg.corners==2) {
                for(int pass=0;pass<cfg.grow;++pass) {
                    check(options.cancellation);
                    bool any=false;
                    for(int y=0;y<h;++y)for(int x=0;x<w;++x) {
                        auto i=std::size_t(y)*w+x;
                        if(out[i] || !permits(x,y))continue;
                        auto extend=[&](int u,int v) {
                            return inside(u,v) && out[std::size_t(v)*w+u] &&
                                   sample(u,v).a<=sample(x,y).a;
                        };
                        if(extend(x-1,y)||extend(x+1,y)||extend(x,y-1)||extend(x,y+1)) {
                            seeds[i]=1;any=true;
                        }
                    }
                    if(!any)break;
                    for(std::size_t i=0;i<count;++i)if(seeds[i])out[i]=1;
                }
            } else {
                canvas::scale_mask(out,seeds,w,h,cfg.grow,cfg.corners==1,options.cancellation);
                out.swap(seeds);
            }
        }
        for(int y=0;y<h;++y) {
            check(options.cancellation);
            for(int x=0;x<w;++x) {
                const auto i=std::size_t(y)*w+x;
                if(out[i] && permits(x,y))mask.set(x,y);
            }
        }
    }
    void particles() {
        const bool gaps=cfg.input==Form::Brush && !selecting;
        BinaryMask visited(w,h),marked(w,h);
        std::vector<MaskPoint> cluster;
        auto target=[&](int x,int y) {
            auto c=sample(x,y);
            const auto limit=cfg.tolerance*257u;
            bool ink=c.a>limit && difference(c,Pixel::rgba8(255,255,255))>limit;
            return gaps?!ink:ink;
        };
        constexpr int dx[]{-1,1,0,0,1,1,-1,-1},dy[]{0,0,1,-1,1,-1,1,-1};
        const auto box=mask.extent({0,0,w,h});
        for (int y=box.y;y<box.y+box.height;++y) {
            check(options.cancellation);
            for(int x=box.x;x<box.x+box.width;++x) {
                if (visited.test(x,y)||!mask.test(x,y)||!target(x,y))continue;
                cluster.clear();cluster.push_back({x,y});visited.set(x,y);
                int l=x,t=y,r=x,b=y;
                bool exterior=false;
                for(std::size_t n=0;n<cluster.size();++n) {
                    auto p=cluster[n];
                    for(int k=0;k<(cfg.diagonal?8:4);++k) {
                        auto u=p.x+dx[k],v=p.y+dy[k];
                        if(!inside(u,v)) {exterior=true;continue;}
                        if(visited.test(u,v)||!target(u,v))continue;
                        if(!mask.test(u,v)) {exterior=true;continue;}
                        visited.set(u,v);
                        cluster.push_back({u,v});
                        l=std::min(l,u);r=std::max(r,u);t=std::min(t,v);b=std::max(b,v);
                    }
                }
                if (!exterior && std::max(r-l,b-t)<cfg.diameter)
                    for (auto p:cluster)marked.set(p.x,p.y);
            }
        }
        mask=std::move(marked);
    }
    void magnet() {
        for(auto& p:points) {
            check(options.cancellation);
            int px=int(p.x),py=int(p.y);
            if (!inside(px,py)) continue;
            const double radius=std::min<double>(cfg.diameter*.5,std::max(w,h));
            double best=0;
            for(int y=std::max(0,int(py-radius));y<=std::min(h-1,int(py+radius));++y)
                for(int x=std::max(0,int(px-radius));x<=std::min(w-1,int(px+radius));++x) {
                    auto delta=std::hypot(double(px-x),double(py-y));
                    if(delta>radius)continue;
                    auto gradient=difference(sample(x-1,y),sample(x+1,y))+difference(sample(x,y-1),sample(x,y+1));
                    double cost=gradient/(1.+delta);
                    if(cost>best){best=cost;p.x=x;p.y=y;}
                }
        }
    }
    Rect solve() {
        if(points.empty())return {};
        const auto a=points.front(),b=points.back();
        if(options.tool==Tool::Gradient) {
            if (a.x==b.x && a.y==b.y) return {};
            return {0,0,w,h};
        }
        if (cfg.input==Form::Flood) flood();
        else if (cfg.input==Form::Brush || cfg.input==Form::Line || curve_input(cfg.input)) {
            if(cfg.input!=Form::Brush)points=construct_paths(points,cfg).front();
            StylosRangeBrush stamp({a.x,a.y},a.pressure,float(cfg.diameter)*.5f,cfg.pressure,options.pen.input_platform);
            for(std::size_t n=0;n<points.size();++n) {
                const auto& p=points[n];
                stamp.append(mask,{p.x,p.y},p.pressure,n+1==points.size());
            }
        } else if(cfg.input==Form::Box || cfg.input==Form::Ellipse) {
            const int l=int(std::max(0.,std::floor(std::min(a.x,b.x)))),t=int(std::max(0.,std::floor(std::min(a.y,b.y))));
            const int r=int(std::min(double(w),std::ceil(std::max(a.x,b.x)))),bottom=int(std::min(double(h),std::ceil(std::max(a.y,b.y))));
            const double rx=std::abs(a.x-b.x)/2,ry=std::abs(a.y-b.y)/2;
            for (int y=t;y<bottom;++y)
                for (int x=l;x<r;++x)
                    if (cfg.input==Form::Box || (rx>0 && ry>0 &&
                        std::hypot((x+.5-(a.x+b.x)/2)/rx,(y+.5-(a.y+b.y)/2)/ry)<=1.))
                        mask.set(x,y);
        } else {
            if (cfg.input==Form::Polygon)points=construct_paths(points,cfg).front();
            if (cfg.output==Output::Magnetic)magnet();
            std::vector<MaskPoint> poly;
            for(auto p:points) {
                MaskPoint v{int(std::round(p.x)),int(std::round(p.y))};
                if(poly.empty() || poly.back()!=v)poly.push_back(v);
            }
            if(poly.size()>2) mask_polygon(mask,poly,INT64_MAX,PolygonEdgeMode::HalfOpen);
        }
        if (cfg.area==AreaRule::Enclosed) enclose();
        else if(cfg.area==AreaRule::Particles)particles();
        return mask.extent({0,0,w,h});
    }
    bool solid(Rect region,const Raster& source,Pixel color) {
        auto dest=source;
        const auto paint=Pixel::rgba8((color.r+128)/257,(color.g+128)/257,(color.b+128)/257);
        bool dirty=false;
        const auto right=region.x+region.width;
        for(int y=region.y;y<region.y+region.height;++y) {
            check(options.cancellation);
            auto inside=[&](int x){return mask.test(x,y) && permits(x,y);};
            for(int x=region.x;x<right;) {
                while(x<right && !inside(x))++x;
                int begin=x;
                while(x<right && inside(x))++x;
                solid_runs::store(dest,source,paint,y,begin,x,[&](int,int,int) {dirty=true;});
            }
        }
        check(options.cancellation);
        return dirty && commit(std::move(dest));
    }
    bool paint(Rect region) {
        if (region.width<=0 || region.height<=0 || !cfg.opacity)return false;
        const auto& d=doc.data;
        auto& r=*d.active_plane()->raster;
        auto primary=unpack(options.color),secondary=unpack(options.secondary_color);
        const auto a=points.front(),b=points.back();
        const bool gradient=options.tool==Tool::Gradient;
        const bool erase=(cfg.erase || !primary.a || cfg.output==Output::EraseClosed || (cfg.output==Output::Clean && cfg.input==Form::Box));
        std::array<double,6> transform{};
        std::optional<Ramp> ramp;
        std::optional<ContourRamp> fields;
        if(gradient) {
            if(erase && !primary.a)primary.a=65535;
            ramp.emplace(cfg.ramp,primary,secondary);
            transform=ramp_transform(cfg.ramp,a,b);
        } else if(contours(cfg.output)) {
            fields.emplace(region,mask,w,h,cfg.ramp,primary,[&](int x,int y){return sample(x,y);},
                           options.cancellation,cfg.diagonal);
        }
        if(!gradient && !fields && !erase && !cfg.blend && cfg.opacity==100 && primary.a==65535 &&
           cfg.area!=AreaRule::Enclosed && !layer.appearance.lock_alpha && r.depth==32)
            return solid(region,r,primary);
        // Including a transparent contour replaces premultiplied colour
        // in the flooded area. Ordinary source-over would leave an opaque
        // interior fully opaque, even at the transparent boundary.
        const bool replace_alpha=fields && cfg.ramp.clear==BoundaryInk::Include &&
                                  !erase && !layer.appearance.lock_alpha;
        const auto n=std::size_t(region.width);
        std::vector<float> back(3*n),front(3*n),blended(3*n),alpha(n),map(gradient?2*n:0);
        std::vector<Pixel> previous(n);
        Raster dest=r;
        bool dirty=false;
        for (int y=region.y;y<region.y+region.height;++y) {
            check(options.cancellation);
            if (gradient) canvas::affine_map(transform,region.x,y,region.width,1,map,options.cancellation);
            bool nonempty=false;
            for (std::size_t i=0;i<n;++i) {
                const int x=region.x+int(i);
                if (!(gradient||mask.test(x,y)) || !permits(x,y)) {alpha[i]=-1;continue;}
                Pixel ink=primary;
                if(ramp)ink=ramp->sample(map[i],map[i+n],x+x0,y+y0);
                else if(fields) {
                    auto next=fields->color(x,y);
                    if(!next){alpha[i]=-1;continue;}
                    ink=*next;
                }
                auto base=previous[i]=r.pixel(x,y);
                nonempty=true;
                front[i]=ink.r/65535.f;
                front[n+i]=ink.g/65535.f;
                front[2*n+i]=ink.b/65535.f;
                alpha[i]=cfg.opacity*.01f*((erase && !ramp)?1.f:ink.a/65535.f);
                if(cfg.area==AreaRule::Enclosed)alpha[i]*=coverage.at(x,y)/255.f;
                back[i]=base.r/65535.f;back[n+i]=base.g/65535.f;back[2*n+i]=base.b/65535.f;
            }
            if (!nonempty) continue;
            if (!erase) canvas::blend(canvas::Blend(cfg.blend),back,front,blended);
            for(std::size_t i=0;i<n;++i) {
                if(alpha[i]<0 || (!replace_alpha && !alpha[i]))continue;
                const int x=region.x+int(i);
                const auto base=previous[i];
                const float ba=base.a/65535.f,fa=alpha[i];
                const float retained=ba*(1-(replace_alpha?cfg.opacity*.01f:fa));
                const float out=fa+retained;
                auto over=[&](std::size_t k){
                    return unit(out>0?(std::lerp(front[k],blended[k],ba)*fa + back[k]*retained)/out:back[k]);
                };
                Pixel next=erase?Pixel{base.r,base.g,base.b,unit(ba*(1-fa))}:Pixel{over(i),over(i+n),over(i+2*n),unit(out)};
                if(layer.appearance.lock_alpha) {
                    if(!base.a || erase)continue;
                    next.a=base.a;
                }
                if (r.depth==32)next=Pixel::rgba8((next.r+128)/257,(next.g+128)/257,(next.b+128)/257,(next.a+128)/257);
                if (next==base)continue;
                dest.set_pixel(x,y,next);
                dirty=true;
            }
        }
        if (!dirty)return false;
        check(options.cancellation);
        // The data is captured before the transaction and never sampled
        // again after committing. The old raster remains the undo snapshot.
        return commit(std::move(dest));
    }
    bool commit(Raster dest) {
        doc.transact(options.tool==Tool::Gradient?"@studioTools.gradient":"@studioTools.fillRegion",
          [&](DocumentData& data) {
            auto& plane=*data.active_plane();
            plane.raster=std::move(dest);
            plane.pixels_changed=true;
            plane.ink.reset();
          },HistorySelection::PreserveCurrent);
        return true;
    }
};
} // namespace

bool apply_region(Document& doc,const StrokeOptions& o,Rect* local_damage,const PreviewScene* prepared) {
    if(local_damage)*local_damage={};
    if(!o.input_path || o.input_path->empty())return false;
    const auto& d=doc.data;
    const auto& layer=d.layers.at(d.current_layer);
    if(o.tool==Tool::SelectRegion) {
        const auto size=selection_carrier_size(doc.region_selection,d.base.width(),d.base.height());
        auto origin=doc.region_selection.origin;
        Field field(doc,o,layer,true,origin[0],origin[1],size[0],size[1],prepared);
        auto box=field.solve();
        auto next=combine_selection_mask(doc.region_selection,SelectionCombine(o.process.combine),
            d.base.width(),d.base.height(),box,field.mask);
        if(next==doc.region_selection)return false;
        check(o.cancellation);
        doc.select_region_with_effect(std::move(next),"@studioTools.selectRegion");
        return true;
    }
    if (o.tool!=Tool::FillRegion && o.tool!=Tool::Gradient)throw std::invalid_argument("fill.invalid");
    auto* plane=d.active_plane();
    if(!plane || !plane->raster || !plane->raster->can_edit()) throw std::invalid_argument("studioTools.writable");
    if(o.tool==Tool::Gradient && o.process.ramp.new_layer && !o.process.erase && unpack(o.color).a) {
        // Draw into a detached, page-sized layer. A cancelled or empty drag
        // leaves no empty layer or separate layer-creation undo step.
        DocumentData data;data.base=d.base;data.dga=d.dga;data.current_layer=0;
        data.layers.push_back(make_layer(data.base,{.depth=plane->raster->depth}));
        Document empty(std::move(data));
        empty.region_selection=doc.region_selection;
        auto normal=o;
        normal.process.ramp.new_layer=false;
        if(!apply_region(empty,normal))return false;
        auto result=std::move(empty.data.layers.front());
        check(o.cancellation);
        doc.transact("@studioTools.gradient",[&](DocumentData& next){
            const auto index=std::size_t(next.current_layer)+1;
            next.layers.insert(next.layers.begin()+index,std::move(result));
            next.current_layer=int(index);
        });
        return true;
    }
    Field f(doc,o,layer,false,layer.common.x,layer.common.y,plane->raster->width,plane->raster->height,prepared);
    auto bounds=f.solve();
    if(!f.paint(bounds))return false;
    if(local_damage)*local_damage=bounds;
    return true;
}
} // namespace retas::studio
