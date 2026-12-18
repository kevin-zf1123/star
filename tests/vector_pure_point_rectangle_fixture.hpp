#pragma once
// Independent positional source and structural Point split oracle, shared by
// Paint212 and Select208. No production split/detach/materializer builds want.
#include "retas/document.hpp"
#include "retas/vector_face_archive.hpp"
#include <algorithm>
#include <array>
namespace pure_partial_fixture {
using namespace retas;
using VectorWirePools=std::array<std::vector<std::pair<int,Bytes>>,6>;
inline void vector_refs(Writer& w,std::initializer_list<int> ids){w.i32(int(ids.size()));for(int id:ids)w.i32(id);}
inline Bytes vector_pools(const VectorWirePools& pools){Writer out;for(const auto& records:pools){Writer p;for(const auto& [id,b]:records){p.i32(id);p.section(b);}out.section(p.data);}return out.data;}
inline Bytes vector_common(int w,int h,int depth,double dpi,int x=0,int y=0,std::uint64_t color=0){
    Writer out;out.i32(w);out.i32(h);out.i32(depth);out.f64(dpi);out.string("vector literal");
    for(int v:{0,1,1,0,0})out.i32(v);out.u64(color);out.i32(x);out.i32(y);
    for(int i=0;i<2;++i){out.f64(0);out.i32(-1);out.f64(0);}out.i32(100);out.i32(1);out.i32(1);out.u8(0x91);return out.data;
}
inline Bytes vector_file(int w,int h,int depth,std::uint32_t root,std::uint32_t plane,const Bytes& owner,const Bytes& plane_specific,int x=0,int y=0,std::uint64_t plane_color=0){
    Writer base;const auto length=[&](double v){base.f64(v);base.i32(0);base.f64(144);};
    length(w);length(h);base.i32(0);for(int i=2;i<14;++i)length(i);base.f64(100);length(w);length(h);base.f64(144);base.f64(144);base.i32(0);base.u8(0x92);
    Writer p;p.section(vector_common(0,0,0,2304,0,0,plane_color));p.section(plane_specific);p.u8(0x93);
    Writer planes;planes.i32(1);planes.i32(0);planes.u32(plane);planes.section(p.data);planes.u8(0x94);
    Writer layer;layer.section(vector_common(w,h,depth,144,x,y));layer.section(owner);layer.section(planes.data);layer.u8(0x95);
    Writer layers;layers.i32(1);layers.i32(0);layers.u32(root);layers.section(layer.data);layers.u8(0x96);
    Writer out;out.raw(ascii("CCEL"));out.u16(0x100);out.section(Bytes{0xca,0xfe});out.section(base.data);out.section(layers.data);out.u8(0x97);return out.data;
}
inline Bytes vector_paint_fixture(int depth=32,std::uint32_t root=0x21200000,int x=0,int y=0,unsigned material=1,const Bytes& leaf={},const std::vector<Bytes>& nodes={}){
    VectorWirePools base,face;
    constexpr std::array<std::array<int,2>,4> coords{{{128,128},{384,128},{384,384},{128,384}}};
    for(int id=0;id<4;++id){Writer v;v.i32(coords[id][0]);v.i32(coords[id][1]);vector_refs(v,{id,(id+3)%4});v.u8(0xa1);base[0].push_back({id,v.data});
        Writer s;s.i32(id);s.i32((id+1)%4);s.i32(5);s.i32(7);s.i32(0);vector_refs(s,{});s.u8(0xa2);base[2].push_back({id,s.data});}
    Writer m;vector_refs(m,{0,1,2,3});m.u32(3);m.i32(-1);m.i32(0);m.i32(0);m.i32(1);m.i32(0);for(int v:{128,128,385,385,0,0,0,0})m.i32(v);m.i32(-1);m.i32(-1);m.u8(0xa3);base[3].push_back({0,m.data});
    const auto loop=[](int selector,int region){Writer w;w.i32(1);w.i32(0);w.i32(selector);w.i32(region);for(int v:{128,128,385,385})w.i32(v);w.u8(0xa4);return w.data;};
    face[0].push_back({0,loop(0,-1)});Writer region;region.section(loop(1,0));vector_refs(region,{});vector_refs(region,{0});region.u8(0xa5);face[1].push_back({0,region.data});
    Writer f;f.i32(0);f.u32(0x12340000|material);if(material==1)f.u64(0xffff00000000ffffull);else if(material==2||material==4)f.i32(0);f.u8(0xa6);face[2].push_back({0,f.data});
    // Malformed inactive gradnode is retained; only material pools are visited
    // by geometry. An orphan node alone does not prohibit solid Resolution.
    if(nodes.empty())face[3].push_back({0,Bytes{0xde,0xad}});else for(std::size_t i=0;i<nodes.size();++i)face[3].push_back({int(i),nodes[i]});
    if(material==2)face[4].push_back({0,leaf});if(material==4)face[5].push_back({0,leaf});
    Writer bh,fh;for(int v:{3,-1,3,0,-1,-1})bh.i32(v);for(int v:{0,0,0,nodes.empty()?0:int(nodes.size())-1,material==2?0:-1,material==4?0:-1})fh.i32(v);bh.u8(0xa7);fh.u8(0xa8);
    Writer core;core.section(bh.data);core.section(fh.data);core.section(vector_pools(base));core.section(vector_pools(face));core.u8(0xa9);
    Writer border,bs,topology;vector_refs(topology,{0});vector_refs(topology,{0});topology.u8(0xba);bs.section(topology.data);vector_refs(bs,{0});bs.u8(0xbb);
    border.section(vector_common(0,0,0,2304));border.section(bs.data);border.u8(0xbc);
    Writer owner;owner.section(core.data);owner.section(border.data);owner.u8(0xbd);Writer ps;vector_refs(ps,{0});vector_refs(ps,material==2?std::initializer_list<int>{0}:std::initializer_list<int>{});vector_refs(ps,material==4?std::initializer_list<int>{0}:std::initializer_list<int>{});ps.u8(0xbe);
    return vector_file(32,24,depth,root,0x22100001,owner.data,ps.data,x,y);
}
}
namespace known_point_oracle {
using namespace retas;using pure_partial_fixture::vector_paint_fixture;
inline void refs(Writer& w,const std::vector<int>& ids){w.i32(int(ids.size()));for(int id:ids)w.i32(id);}
inline DocumentData paint_source(int depth,unsigned root,unsigned alias){auto d=decode_cel(vector_paint_fixture(depth,root));auto& owner=d.layers[0];auto a=decode_vector_paint_archive(owner);a.border.vertices={0,1,2,3};a.border.models={0};a.border.regions={0,1};a.loops[0].value.region=1;a.regions.push_back({1,{{{},1,{},{}},{0},{}},{0xea}});a.face_high_water[1]=1;a.base.models[0].value.line=0;a.base.models[0].value.scalars={128,128,385,385,111,111,402,402};VectorLine line;line.members={{0,1}};line.half_width_bits=0x41800000;line.color=0xffffffff00000000ull;line.archived_bounds={111,111,402,402};a.base.lines={{0,line,{0xe8}}};a.base.high_water[5]=0;Plane p;p.family=alias;p.common=owner.planes[0].common;Writer links;refs(links,{0});links.u8(0xc7);p.specific=links.data;owner.planes.push_back(p);owner.current_plane=1;owner.specific=encode_vector_paint_archive(a);return d;}
inline DocumentData paint_partial_expected(const DocumentData& source){auto d=source;auto a=decode_vector_paint_archive(source.layers[0]);a.base.vertices[0].value.subcurves={3,4};a.base.vertices[1].value.subcurves={1,6};a.base.vertices.push_back({4,{160,128,{4,0}},{}});a.base.vertices.push_back({5,{224,128,{0,6}},{}});a.border.vertices={0,1,2,3,4,5};
    a.base.subcurves.erase(a.base.subcurves.begin());for(auto& sc:a.base.subcurves)sc.value.model=3;a.base.subcurves.push_back({0,{4,5,192,128,0,{}},{}});a.base.subcurves.push_back({4,{0,4,144,128,1,{}},{}});a.base.subcurves.push_back({6,{5,1,304,128,3,{}},{}});std::ranges::sort(a.base.subcurves,{},&VectorPoolRecord<VectorSubcurve>::index);
    auto middle=a.base.models[0].value,prefix=middle,suffix=middle;middle.flags=0x33;prefix.flags=0x23;suffix.flags=0x13;middle.line=-1;prefix.line=0;suffix.line=1;middle.subcurves={0};prefix.subcurves={4};suffix.subcurves={6,1,2,3};middle.crosspoints={1,2};prefix.crosspoints={-1,0};suffix.crosspoints={3,-1};middle.scalars={160,128,225,129,144,112,241,145};prefix.scalars={128,128,161,129,112,112,177,145};suffix.scalars={128,128,385,385,112,112,401,401};a.base.models={{0,middle,{}},{1,prefix,{}},{3,suffix,{}}};a.border.models={1,0,3};
    a.base.crosspoints.clear();for(int id=0;id<4;++id){const unsigned x=id<2?160:224;const bool first=id%2;VectorCrosspoint cp;cp.words={1,1,first?0u:0x3f800000u,first?0u:0x3f800000u,x,first?144u:112u,0,0,x,128,0,0,x,first?112u:144u};a.base.crosspoints.push_back({id,cp,{}});}
    auto suffix_line=a.base.lines[0].value;a.base.lines[0].value.members={{1,1}};a.base.lines[0].value.archived_bounds={112,112,177,145};suffix_line.members={{3,1}};suffix_line.archived_bounds={112,112,401,401};a.base.lines.push_back({1,suffix_line,{}});a.base.high_water={5,-1,6,3,3,1};a.loops[0].value.members={{3,0},{0,0},{1,0}};a.regions[0].value.outer.members={{1,1},{0,1},{3,1}};d.layers[0].specific=encode_vector_paint_archive(a);Writer links;refs(links,{1,0});links.u8(0xc7);d.layers[0].planes[1].specific=links.data;return d;
}
}
