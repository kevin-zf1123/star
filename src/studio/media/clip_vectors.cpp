#include "clip_vectors.hpp"
#include "../../tools/brush/vector_ink.hpp"
#include "../../io/brush/sut_material.hpp"
#include "retas/brush/csp_path.hpp"
#include <bit>
#include <numeric>

namespace retas::studio::media::clip_detail {
namespace {
using namespace brush;
namespace cp=brush::csp504;
int grid(double x) {
    const double raw=std::round(x*16.);
    supports(std::isfinite(raw) && raw>=INT32_MIN && raw<=INT32_MAX);
    return int(raw);
}
std::uint32_t bits(double x) {
    const auto v=float(x);
    supports(std::isfinite(v) && v>=0);
    return std::bit_cast<std::uint32_t>(v);
}
VectorStroke native_path(const Stroke& stroke,std::span<const unsigned> flags) {
    VectorStroke path;
    path.geometry.half_width_bits=bits(stroke.diameter*8.);
    const auto& samples=stroke.samples;
    auto at=[&](std::size_t index){return VectorPoint{samples[index].x,samples[index].y};};
    auto previous=[&](std::size_t i){return i && !(flags[i]&1)?i-1:i;};
    auto next=[&](std::size_t i){return i+1<flags.size() && !(flags[i]&1)?i+1:i;};
    auto emit=[&](Sample a,Sample b,VectorPoint through){
        NativeSpan s;
        s.x0=grid(a.x);s.y0=grid(a.y);
        s.x1=grid(b.x);s.y1=grid(b.y);
        if (s.x0==s.x1 && s.y0==s.y1)return;
        s.control_x=grid(2*through.x-std::midpoint(a.x,b.x));
        s.control_y=grid(2*through.y-std::midpoint(a.y,b.y));
        s.width={{0,0,bits(a.width)},{0,bits(1),bits(b.width)}};
        if (path.keys.empty())path.keys.push_back(a);
        path.keys.push_back(b);
        path.geometry.spans.push_back(std::move(s));
    };
    for(std::size_t i=0;i+1<samples.size();++i) {
        const auto j=i+1,l=previous(i),ll=previous(l),r=next(j),rr=next(r);
        cp::Spline spline{};
        auto& q=spline.neighbors;
        q[2]=at(i);q[3]=at(j);
        q[1]=cp::limit_neighbor(q[2],q[3],at(l));q[4]=cp::limit_neighbor(q[3],q[2],at(r));
        q[0]=l==ll?q[1]:cp::limit_neighbor(q[1],q[2],at(ll));
        q[5]=r==rr?q[4]:cp::limit_neighbor(q[4],q[3],at(rr));
        const auto m=cp::evaluate(spline,.5);
        const auto& a=samples[i];const auto& b=samples[j];
        Sample mid{m.x,m.y,std::midpoint(a.pressure,b.pressure),std::midpoint(a.tilt_x,b.tilt_x),
                   std::midpoint(a.tilt_y,b.tilt_y),a.rotation+.5*std::remainder(b.rotation-a.rotation,360.),
                   std::midpoint(a.time_ns,b.time_ns),std::midpoint(a.width,b.width)};
        emit(a,mid,cp::evaluate(spline,.25));
        emit(mid,b,cp::evaluate(spline,.75));
    }
    if(path.geometry.spans.empty()) {
        auto end=samples.front();end.x+=1./16;
        emit(samples.front(),end,at(0));
    }
    return path;
}
} // namespace

brush::Graph VectorBank::curve(Id id) {
    if(!id)return {};
    if(auto it=curves_.find(id);it!=curves_.end())return it->second;
    Query q(source_.db,"SELECT ControlPoints FROM BrushEffectorGraphData WHERE MainId=?");
    q.bind(1,id);supports(q.step());
    auto data=q.data("ControlPoints");
    Reader r(data);
    brush::Graph g;
    while(r.remaining()) {
        const auto x=r.f64(),y=r.f64();
        supports(std::isfinite(x) && std::isfinite(y));
        g.points.push_back({x,y});
    }
    return curves_.emplace(id,std::move(g)).first->second;
}
brush::Dynamics VectorBank::dynamics(const Bytes& bytes) {
    brush::Dynamics result;
    if(bytes.empty())return result;
    Reader r(bytes);
    result.flags=r.u32();
    auto field=[&](double& base,Graph& graph){base=r.f32();graph=curve(r.u32());};
    if(result.flags&16)field(result.minimum,result.pressure);
    if(result.flags&32)field(result.tilt_min,result.tilt);
    if(result.flags&64)field(result.speed_min,result.speed);
    if(result.flags&128)result.random_min=r.f32();
    if((result.flags&32) && r.remaining()>=8) {
        result.tilt_min=r.f32();result.tilt_max=r.f32();
    }
    return result;
}
VectorBank::Tip VectorBank::pattern(Id id) {
    if(!id)return {};
    if(auto it=paper_.find(id);it!=paper_.end())return it->second;
    Query q(source_.db,"SELECT p.Name,o.Attribute,o.BlockData FROM BrushPatternImage p "
                       "JOIN Mipmap m ON p.Mipmap=m.MainId JOIN MipmapInfo n ON m.BaseMipmapInfo=n.MainId "
                       "JOIN Offscreen o ON n.Offscreen=o.MainId WHERE p.MainId=?");
    q.bind(1,id);supports(q.step());
    const auto part=source_.chunks.items.find(q.text("BlockData"));
    supports(part!=source_.chunks.items.end());
    auto attr=q.data("Attribute"),blocks=source_.chunks.read(part->second);
    attr.insert(attr.end(),blocks.begin(),blocks.end());
    auto mask=brush::sut::read_image_blocks(attr,false);
    supports(bool(mask));
    return paper_.emplace(id,Tip{q.text("Name"),std::move(mask)}).first->second;
}
std::shared_ptr<brush::Stroke> VectorBank::stroke(Id id,double diameter) {
    const auto key=std::make_pair(id,diameter);
    auto it=styles_.find(key);
    if(it==styles_.end()) {
        Query q(source_.db,"SELECT * FROM BrushStyle WHERE MainId=?");
        q.bind(1,id);supports(q.step());
        auto p=std::make_shared<brush::Style>();
        auto& s=*p;
        s.size=diameter;
        s.aa=int(q.integer("AntiAlias",1));s.flow=q.real("FlowBase",1.);
        s.hardness=q.real("Hardness",1);s.thickness=q.real("ThicknessBase",1);
        s.spacing=int(q.integer("AutoIntervalType",3));
        s.interval=q.real("IntervalBase",.1);
        s.angle=q.real("RotationBase");
        s.rotation_random=q.real("RotationRandom",1);
        s.rotation_source=unsigned(q.integer("RotationEffector"));
        s.control(Channel::Size)=dynamics(q.data("SizeEffector"));
        s.control(Channel::Opacity)=dynamics(q.data("OpacityEffector"));
        auto paper=pattern(q.integer("TexturePattern"));
        if(paper.mask) {
            s.paper=paper.mask;
            s.texture_strength=q.real("TextureDensityBase",1.);
            s.texture_mode=int(q.integer("TextureComposite"));
            s.texture_scale=q.real("TextureScale",1.);
            s.texture_angle=q.real("TextureAngle");
            s.texture_each=q.integer("TextureFlag")&16;
        }
        s.validate();
        it=styles_.emplace(key,std::make_pair(std::move(paper.name),std::move(p))).first;
    }
    auto out=std::make_shared<brush::Stroke>();
    out->style=it->second.second;out->diameter=diameter;
    out->name=it->second.first.empty()?"@studioTools.draw":it->second.first;
    out->sampler=brush::Sampler::Material;
    return out;
}
void VectorBank::draw(DocumentData& d,Id layer_id) {
    auto& l=source_.nodes.at(layer_id);
    if(!l.stroke)return;
    Query q(source_.db,"SELECT VectorData FROM VectorObjectList WHERE MainId=? AND LayerId=?");
    q.bind(1,l.stroke);q.bind(2,layer_id);supports(q.step());
    auto it=source_.chunks.items.find(q.text("VectorData"));
    supports(it!=source_.chunks.items.end());
    auto bytes=source_.chunks.read(it->second);
    Reader r(bytes);
    auto& owner=d.layers.at(d.current_layer);
    auto& plane=owner.planes.at(owner.current_plane);
    auto ink=std::make_shared<brush::InkLayer>();
    ink->owner=owner.common.runtime_identity;ink->plane=plane.common.runtime_identity;
    ink->vector=true;
    ink->base=retas::Raster(owner.common.width,owner.common.height,32,owner.common.resolution);
    while(r.remaining()) {
        const auto size=r.u32();
        supports(size>=92 && size-4<=r.remaining());
        Reader head(r.take(size-4));
        head.u32();
        auto stride=head.u32();head.u32();
        auto n=head.u32(),encoding=head.u32();
        supports((encoding&0x2081)==0x2081 && stride>=64 && n>0 && n<=r.remaining()/stride);
        head.take(52);
        const auto brush_id=head.u32();
        const auto radius=head.f64();
        supports(std::isfinite(radius) && radius>0 && radius<=capacity::extent);
        auto line=stroke(brush_id,2*radius);
        auto random=line->seed=head.u32();
        line->color=Pixel::rgba8(l.color[0],l.color[1],l.color[2]);
        line->fixed_ink=true;
        std::vector<unsigned> flags;
        for(unsigned i=0;i<n;++i) {
            Reader pt(r.take(stride));
            auto x=pt.f64()+l.offset_x,y=pt.f64()+l.offset_y;
            pt.take(16);
            flags.push_back(pt.u32());
            auto pressure=pt.f32(),altitude=pt.f32(),speed=pt.f32(),rotation=pt.f32();
            pt.f32();
            auto scale=pt.f32();pt.f32();
            supports(std::isfinite(x) && std::isfinite(y) && std::isfinite(speed) && std::isfinite(rotation) &&
                     std::isfinite(pressure) && std::isfinite(altitude) && std::isfinite(scale));
            const auto width=(flags.back()&48u)?0.:scale*line->style->control(Channel::Size).apply(1.,pressure,altitude,speed,random);
            line->samples.push_back({x,y,pressure,90*(1.-altitude),0,rotation,std::uint64_t(i)*1'000'000,width});
        }
        auto path=std::make_shared<VectorStroke>(native_path(*line,flags));
        vector_ink::insert(d,*path);
        line->path=std::move(path);
        ink->strokes.push_back(std::move(line));
    }
    if(!ink->strokes.empty()) {
        vector_ink::update(*ink);
        plane.ink=std::move(ink);
    }
}
} // namespace retas::studio::media::clip_detail
