#include "liquify.hpp"
#include "../brush/vector_ink.hpp"
#include "../../canvas/stroke_projection.hpp"
#include "../../vector/geometry/dga_strokes.hpp"
#include "../../canvas/parallel.hpp"
#include "../../io/cel/vector_line_projection.hpp"
#include "../../vector/edit/vector_graph_edit.hpp"
#include <bit>
#include <algorithm>
#include <numeric>
#include <unordered_map>

namespace retas::drawing_edit {
namespace {
using P=VectorPoint;
using Fits=std::map<int,WarpedCurve>;
using vector_graph_detail::OwnerLists;
using vector_graph_detail::unite;
using Ink=brush::InkLayer;
struct GraphWriter {
    VectorLineArchive graph;
    std::vector<OwnerLists> lists;
    std::unordered_map<int,std::size_t> vertices,curves;
    std::map<int,std::pair<int,double>> sampled;
    std::set<int> altered;
    template<class T> int create(std::vector<VectorPoolRecord<T>>& pool,unsigned kind,T object) {
        auto& top=graph.high_water.at(kind);
        if(top==INT32_MAX)throw std::length_error("DGA identity exhausted");
        int id=++top;
        pool.push_back({id,std::move(object),{}});
        return id;
    }
    VectorVertex& vertex(int key) {return graph.vertices.at(vertices.at(key)).value;}
    VectorSubcurve& curve(int key) {return graph.subcurves.at(curves.at(key)).value;}
    void position(int key,P p) {auto& v=vertex(key);v.x=int(p.x);v.y=int(p.y);}
    explicit GraphWriter(Layer& owner):graph(decode_vector_line_archive(owner)) {
        for(auto& p:owner.planes)
            if(!p.raster)lists.emplace_back(p,nullptr);
            else lists.emplace_back(std::vector<int>{},std::vector<int>{},std::vector<int>{});
        for(std::size_t n=0;n<graph.vertices.size();++n)vertices.emplace(graph.vertices[n].index,n);
        for(std::size_t n=0;n<graph.subcurves.size();++n)curves.emplace(graph.subcurves[n].index,n);
    }
    void write(Layer& layer,const Index& index,const Fits& edits,std::stop_token stop) {
        std::set<int> removed;
        std::vector<int> refresh;
        for (auto& record:graph.models) {
            auto& model=record.value;
            const bool affected=std::ranges::any_of(model.subcurves,[&](int s){
                auto it=edits.find(s);return it!=edits.end() && it->second.changed();
            });
            if(!affected)continue;
            if(stop.stop_requested())throw std::runtime_error("fill.cancelled");
            auto& list=lists.at(index.at(model.line).plane);
            std::vector<int> parts;
            const bool linear=model.flags&1;
            if(linear) {
                for(int id:model.subcurves) {
                    auto& c=curve(id);
                    const auto& a=vertex(c.vertex_a);
                    const auto& b=vertex(c.vertex_b);
                    c.control_x=std::midpoint(a.x,b.x);c.control_y=std::midpoint(a.y,b.y);
                }
                model.flags&=~1u;
            }
            for(int original:model.subcurves) {
                auto it=edits.find(original);
                if(it==edits.end() || !it->second.changed()) {
                    parts.push_back(original);
                    continue;
                }
                auto& fitted=it->second;
                auto& result=fitted.arcs();
                const auto prior=curve(original);
                position(prior.vertex_a,result.front().a);
                position(prior.vertex_b,result.back().b);
                if(result.size()>1)removed.insert(prior.scales.begin(),prior.scales.end());
                int tail=prior.vertex_a;
                for(std::size_t n=0;n<result.size();++n) {
                    const auto& arc=result[n];
                    VectorSubcurve s=prior;
                    s.vertex_a=tail;
                    if(n+1!=result.size()) {
                        s.vertex_b=create(graph.vertices,0,VectorVertex{int(arc.b.x),int(arc.b.y),{}});
                        vertices.emplace(s.vertex_b,graph.vertices.size()-1);
                        list.vertices.push_back(s.vertex_b);
                        sampled.emplace(s.vertex_b,std::pair{original,arc.last});
                    }
                    s.control_x=int(arc.c.x);s.control_y=int(arc.c.y);
                    if (arc.linear) {
                        s.control_x=int(std::round(std::midpoint(arc.a.x,arc.b.x)));
                        s.control_y=int(std::round(std::midpoint(arc.a.y,arc.b.y)));
                    }
                    if(result.size()>1) {
                        s.scales.clear();
                        if(!fitted.original().fixed_width) {
                            auto part=slice(fitted.original(),arc.first,arc.last);
                            for (auto width:part.width_nodes)
                                s.scales.push_back(create(graph.scales,1,VectorLineScale{
                                    std::bit_cast<unsigned>(float(width.scale)),std::bit_cast<unsigned>(float(width.parameter))}));
                        }
                    }
                    int id=original;
                    if(n==0)curve(original)=s;
                    else id=create(graph.subcurves,2,s);
                    if(n>0)vertex(s.vertex_a).subcurves.push_back(id);
                    if(n+1!=result.size())vertex(s.vertex_b).subcurves.push_back(id);
                    else if(n>0) {
                        auto& links=vertex(prior.vertex_b).subcurves;
                        auto old=std::find(links.rbegin(),links.rend(),original);
                        if(old==links.rend())throw std::logic_error("Missing endpoint adjacency");
                        *old=id;
                    }
                    altered.insert(id);
                    tail=s.vertex_b;
                    parts.push_back(id);
                }
            }
            model.subcurves=std::move(parts);
            refresh.push_back(model.line);
        }
        for(const auto& s:graph.subcurves)for(int k:s.value.scales)removed.erase(k);
        std::erase_if(graph.scales,[&](const auto& key){return removed.contains(key.index);});
        for(std::size_t i=0;i<lists.size();++i)if(!layer.planes[i].raster)lists[i].publish(layer.planes[i],nullptr);
        std::ranges::sort(refresh);
        refresh.erase(std::unique(refresh.begin(),refresh.end()),refresh.end());
        std::uint64_t work=0;
        vector_geometry_detail::rebuild_lines(graph,refresh,work,stop,true);
    }
};
Rect shifted(Rect box,const CommonElement& l) {
    if(!box.width || !box.height)return {};
    return {box.x+l.x,box.y+l.y,box.width,box.height};
}
} // namespace
struct LiquidLayer::State {
    std::size_t layer;
    std::set<std::size_t> planes;
    std::shared_ptr<const Index> index;
    std::unique_ptr<Document> source;
    brush::vector_ink::Replay replay;
    Fits edits;
    std::map<int,int> owners;
    std::set<int> changed;
    std::set<int> pending;
    std::map<std::size_t,VectorBounds> damage;
    std::stop_token stop;
    bool parallel;
    unsigned resolution;
    State(const Document& original,std::size_t n,std::set<std::size_t> selection,std::shared_ptr<const Index> base,
          const studio::StrokeOptions& opts):layer(n),planes(std::move(selection)),index(std::move(base)),
          stop(opts.cancellation),parallel(opts.process.parallel),resolution(opts.process.detail) {
        replay.parallel=parallel;replay.stop=stop;
        DocumentData work;work.dga=true;work.base=original.data.base;work.current_layer=0;
        work.layers.push_back(original.data.layers.at(layer));
        source=std::make_unique<Document>(std::move(work));
        if(!opts.process.whole_canvas)source->region_selection=original.region_selection;
        if(!index)index=std::make_shared<Index>(source->data.layers[0]);
    }
    bool append(const studio::Deformation& world) {
        const auto& l=source->data.layers.front().common;
        const auto local=world.local(l.x,l.y,16);
        auto box=Sweep{local.center,local.center,local.radius,local.radius,false}.bounds();
        std::set<int> nearby;
        for(auto hit:index->query(box)) {
            const auto& row=index->at(hit.line);
            if(!planes.contains(row.plane))continue;
            const auto& span=row.stroke.spans.at(hit.span);
            int id=span.subcurve_index;
            if(!edits.contains(id)) {
                WarpedCurve::Inside inside;
                if(source->region_selection.active())inside=[this,x=l.x,y=l.y](P p){
                    return source->region_selection.contains_document(int(std::floor(p.x/16))+x,int(std::floor(p.y/16))+y);
                };
                edits.try_emplace(id,span,std::move(inside));
                owners.emplace(id,hit.line);
            }
            nearby.insert(id);
        }
        // Revisit a previously moved curve even after the pointer has left
        // the original index cell. Baseline bounds alone lose that contact.
        for(auto& [id,curve]:edits)if(intersects(curve.bounds(),box))nearby.insert(id);
        bool moved=false;
        for(int id:nearby) {
            if(stop.stop_requested())throw std::runtime_error("fill.cancelled");
            auto& arc=edits.at(id);
            if(!arc.advance(local))continue;
            const auto plane=index->at(owners.at(id)).plane;
            auto& region=damage[plane];
            unite(region,arc.bounds());
            pending.insert(id);moved=true;
        }
        return moved;
    }
    // When every moved strand is a textured one, its native line is
    // suppressed by the renderer. Supply the final quadratic shapes to the
    // material engine directly. Native pool IDs are allocated only once,
    // when the stroke is committed.
    bool preview_ink_only(Layer& owner,const Layer& original,const Lines& lines,
                          const PreviewScene& view) {
        std::map<std::size_t,Lines> targets;
        for(auto id:lines) {
            const auto& entry=index->at(id);
            auto& ink=original.planes.at(entry.plane).ink;
            if(!ink || !ink->vector || !StrokeProjection::has_material(view,layer,entry.plane) ||
               std::ranges::find(ink->textured_lines,id)==ink->textured_lines.end())return false;
            targets[entry.plane].insert(id);
        }
        int temporary=-1;
        for(auto& [plane,selection]:targets) {
            auto& ink=original.planes.at(plane).ink;
            std::map<int,std::pair<int,double>> samples;
            std::vector<brush::NativeStroke> next;
            for(auto& item:ink->strokes) {
                const auto& path=item->path->geometry;
                if(!selection.contains(path.line))continue;
                auto& stroke=next.emplace_back();
                stroke.line=path.line;stroke.color=path.color;stroke.half_width_bits=path.half_width_bits;
                std::set<int> curved;
                for(auto& span:path.spans)if(span.linear && changed.contains(span.subcurve))
                    curved.insert(span.model);
                stroke.spans.reserve(path.spans.size());
                for(auto& span:path.spans) {
                    if(!changed.contains(span.subcurve)) {
                        auto& out=stroke.spans.emplace_back(span);
                        if(span.linear && curved.contains(span.model)) {
                            out.linear=false;
                            out.control_x=std::midpoint(span.x0,span.x1);
                            out.control_y=std::midpoint(span.y0,span.y1);
                        }
                        continue;
                    }
                    const auto& fit=edits.at(span.subcurve);
                    int start=span.vertex_a;
                    for(const auto& part:fit.arcs()) {
                        auto& out=stroke.spans.emplace_back(span);
                        out.vertex_a=start;
                        if(&part!=&fit.arcs().back()) {
                            if(temporary==INT32_MIN)throw std::length_error("DGA identity exhausted");
                            out.vertex_b=temporary--;
                            samples.emplace(out.vertex_b,std::pair{span.subcurve,part.last});
                        }
                        start=out.vertex_b;
                        out.x0=int(part.a.x);out.y0=int(part.a.y);
                        out.x1=int(part.b.x);out.y1=int(part.b.y);
                        out.linear=false;
                        out.control_x=part.linear?int(std::round(std::midpoint(part.a.x,part.b.x))):int(part.c.x);
                        out.control_y=part.linear?int(std::round(std::midpoint(part.a.y,part.b.y))):int(part.c.y);
                        if(fit.arcs().size()>1 && !out.fixed_width) {
                            out.width.clear();
                            auto subsection=slice(fit.original(),part.first,part.last);
                            for(auto& k:subsection.width_nodes)out.width.push_back({-1,
                                std::bit_cast<unsigned>(float(k.parameter)),std::bit_cast<unsigned>(float(k.scale))});
                        }
                    }
                }
            }
            auto revision=brush::vector_ink::reconcile_paths(ink,std::move(next),selection,{},&samples,&replay);
            owner.planes[plane].ink=std::move(revision.layer);
            if(revision.damage.width)unite(damage[plane],grid(revision.damage));
        }
        return true;
    }
    bool flush(DocumentData& dest,bool final,std::shared_ptr<const PreviewScene>& scene,
               std::vector<Rect>& updates,std::shared_ptr<const Index>& committed) {
        if(pending.empty() && !final)return false;
        std::vector<WarpedCurve*> work;
        for(auto id:pending)work.push_back(&edits.at(id));
        canvas::parallel_tiles(work.size(),parallel,stop,[&](std::size_t i){work[i]->fit(resolution);});
        for(auto id:pending) {
            if(edits.at(id).changed())changed.insert(id);
            else changed.erase(id);
        }
        pending.clear();
        const auto& original=source->data.layers[0];
        auto& owner=dest.layers.at(layer);
        Lines lines;
        for (auto id:changed)lines.insert(owners.at(id));
        std::shared_ptr<const Index> fresh=index;
        bool only_ink=!lines.empty() && !final && scene && preview_ink_only(owner,original,lines,*scene);
        if(!lines.empty() && !only_ink) {
            auto patch=index->extract(*source,std::move(lines));
            auto& edited=patch.doc->data.layers.front();
            GraphWriter writer(edited);
            writer.write(edited,*index,edits,stop);
            CurveUpdate change{writer.graph,writer.sampled,writer.altered};
            Layer updated;
            if(final || !scene) {
                auto previous=dest.current_layer;
                dest.current_layer=int(layer);
                fresh=index->publish(dest,patch,&updated,&change);
                dest.current_layer=previous;
            } else fresh=index->stage(patch,edited,&updated,&change);
            for (auto id:fresh->replacement()) {
                const auto& entry=fresh->at(id);
                for(const auto& span:entry.stroke.spans)
                    if(writer.altered.contains(span.subcurve_index))unite(damage[entry.plane],span.bounds);
            }
            if(final && layer==std::size_t(dest.current_layer))committed=fresh;
            for(auto plane:planes) {
                auto& ref=original.planes.at(plane);
                if(!ref.ink || !ref.ink->vector)continue;
                if(std::ranges::none_of(ref.ink->textured_lines,[&](auto id){return patch.captured.contains(id);}))continue;
                auto paths=brush::projected_strokes(updated,plane,writer.graph);
                auto coat=brush::vector_ink::reconcile_paths(ref.ink,std::move(paths),patch.captured,
                                                             fresh->parents(),&writer.sampled,&replay);
                owner.planes[plane].ink=std::move(coat.layer);
                if(coat.damage.width)unite(damage[plane],grid(coat.damage));
            }
        } else if (lines.empty() && !damage.empty()) {
            // Returning to baseline must also remove any previous preview.
            replay.last.clear();
            for(auto plane:planes)owner.planes[plane].ink=original.planes[plane].ink;
            if(!scene) {
                owner.specific=original.specific;
                for(auto plane:planes)owner.planes[plane].specific=original.planes[plane].specific;
            }
        }
        for(auto [plane,box]:damage) {
            const auto local=pixels(box,owner.common.width,owner.common.height);
            if(!local.width || !local.height)continue;
            updates.push_back(shifted(local,owner.common));
            if(!scene)continue;
            auto& p=owner.planes[plane];
            if (!StrokeProjection::supports(*scene,layer,plane)) {
                scene.reset();
                continue;
            }
            static const std::vector<int> none;
            if(!only_ink) {
                auto art=fresh->render(plane,grid(local,1),p.ink?p.ink->textured_lines:none);
                std::vector<TileCoord> touched;
                scene=std::make_shared<PreviewScene>(StrokeProjection::redraw(*scene,art,layer,plane,local,touched));
            }
            if(p.ink && StrokeProjection::has_material(*scene,layer,plane))
                scene=std::make_shared<PreviewScene>(StrokeProjection::material(*scene,layer,plane,p.ink->rendered));
        }
        damage.clear();
        return !changed.empty();
    }
};
LiquidLayer::LiquidLayer(const Document& d,std::size_t layer,std::set<std::size_t> planes,
                         std::shared_ptr<const Index> index,const studio::StrokeOptions& o)
    :state_(std::make_unique<State>(d,layer,std::move(planes),std::move(index),o)){}
LiquidLayer::~LiquidLayer()=default;
bool LiquidLayer::append(const studio::Deformation& step){return state_->append(step);}
bool LiquidLayer::flush(DocumentData& dest,bool final,std::shared_ptr<const PreviewScene>& scene,
                        std::vector<Rect>& rectangles,std::shared_ptr<const Index>& fresh) {
    return state_->flush(dest,final,scene,rectangles,fresh);
}
std::size_t LiquidLayer::visited()const{return state_->edits.size();}
} // namespace retas::drawing_edit
