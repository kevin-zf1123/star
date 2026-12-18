#pragma once
#include "vector_document_geometry_fixture.hpp"
// GENERATED ASM-derived literal oracle; never calls cutter/geometry/width production helpers.
namespace lcol_oracle {
using namespace retas;using namespace retas_test;
constexpr std::uint64_t old_color=0xfedcba9876543210ull,new_color=0xffff56789abcdef0ull;
inline void refs(Writer& w,const std::vector<int>& ids){w.i32(int(ids.size()));for(auto id:ids)w.i32(id);}
inline Bytes fixture(int depth,int selector,bool after){
 VectorWirePools pools;
 const std::vector<std::array<int,3>> vertices=after?std::vector<std::array<int,3>>{{0,0,128},{1,512,128},{2,128,128},{3,256,128}}:std::vector<std::array<int,3>>{{0,0,128},{1,512,128}};
 for(auto v:vertices){Writer w;w.i32(v[1]);w.i32(v[2]);if(!after)refs(w,{0});else if(v[0]==0)refs(w,{1});else if(v[0]==1)refs(w,{3});else if(v[0]==2)refs(w,{1,0});else refs(w,{0,3});if(v[0]<2)w.u8(0xa1+v[0]);pools[0].push_back({v[0],w.data});}
 const std::vector<std::array<unsigned,3>> scales=after?std::vector<std::array<unsigned,3>>{{0,0,0x3fa00000},{1,0x3f800000,0x3fc00000},{2,0,0x3f800000},{3,0x3f800000,0x3fa00000},{6,0,0x3fc00000},{7,0x3f800000,0x40000000}}:std::vector<std::array<unsigned,3>>{{0,0,0x3f800000},{1,0x3f800000,0x40000000}};
 for(auto n:scales){Writer w;w.u32(n[2]);w.u32(n[1]);if(!after)w.u8(0xe1+n[0]);pools[1].push_back({int(n[0]),w.data});}
 const std::vector<std::array<int,6>> subs=after?std::vector<std::array<int,6>>{{0,2,3,192,0,0},{1,0,2,64,1,2},{3,3,1,384,3,6}}:std::vector<std::array<int,6>>{{0,0,1,256,0,0}};
 for(auto s:subs){Writer w;w.i32(s[1]);w.i32(s[2]);w.i32(s[3]);w.i32(128);w.i32(s[4]);refs(w,{s[5],s[5]+1});if(!after)w.u8(0xb1);pools[2].push_back({s[0],w.data});}
 const std::map<int,std::array<int,8>> caches{{1,{0,128,129,129,-1,127,130,130}},{0,{128,128,257,129,127,126,258,130}},{3,{256,128,513,129,254,126,515,131}}};
 const std::map<int,std::array<int,2>> cp{{1,{-1,0}},{0,{1,2}},{3,{3,-1}}};
 const auto model_line=[&](int m){return m==0?1:m==1?(selector?0:2):(selector?2:0);};
 for(int id:after?std::vector<int>{0,1,3}:std::vector<int>{0}){Writer w;refs(w,{id});w.u32(after?(id==0?0x31:id==1?0x21:0x11):1);w.i32(after?model_line(id):0);for(int i=0;i<2;++i){w.i32(0);w.i32(-1);}if(after){for(auto v:caches.at(id))w.i32(v);for(auto v:cp.at(id))w.i32(v);}else{for(auto v:{0,128,513,129,-2,126,515,131,-1,-1})w.i32(v);w.u8(0xb2);}pools[3].push_back({id,w.data});}
 if(after)for(int i=0;i<4;++i){const int x=i<2?128:256;const bool start=i%2;Writer w;w.u32(1);w.u32(1);w.u32(start?0:0x3f800000);w.u32(start?0:0x3f800000);for(int v:{x,start?129:126,0,0,x,128,0,0,x,start?126:129})w.i32(v);pools[4].push_back({i,w.data});}
 for(int id:after?std::vector<int>{0,1,2}:std::vector<int>{0}){Writer w;const int mc=id==1?0:id==0?(selector?1:3):(selector?3:1);w.i32(1);w.i32(after?mc:0);w.i32(selector);w.u32(0x3f800000);w.u64(after&&id==1?new_color:old_color);if(after){auto b=caches.at(mc);for(int k=4;k<8;++k)w.i32(b[k]);}else for(int v:{-2,126,515,131})w.i32(v);if(id==0)w.u8(0xb3);pools[5].push_back({id,w.data});}
 Writer header;for(int v:after?std::vector<int>{3,7,3,3,3,2}:std::vector<int>{1,1,0,0,-1,0})header.i32(v);header.u8(0xb4);Writer body;body.raw(vector_pools(pools));body.u8(0xb5);Writer owner;owner.section(header.data);owner.section(body.data);owner.u8(0xb6);
 Writer top,lines,plane;if(after){refs(top,{0,1,2,3});refs(top,{1,0,3});refs(lines,{2,0,1});}else{refs(top,{0,1});refs(top,{0});refs(lines,{0});}top.u8(0xa1);lines.u8(0xb2);plane.section(top.data);plane.section(lines.data);plane.u8(0xc3);
 return vector_file(64,32,depth,0x22100000,0x21210001,owner.data,plane.data);
}
inline DocumentData one_cut_expected(const DocumentData& source){auto d=source;auto a=decode_vector_line_archive(d.layers[0]);
 a.vertices[0].value.subcurves={1};a.vertices[1].value.subcurves={2};a.vertices.push_back({2,{384,128,{1,2}},{}});
 a.scales={{2,{0x3f800000,0},{}},{3,{0x3fe00000,0x3f800000},{}},{4,{0x3fe00000,0},{}},{5,{0x40000000,0x3f800000},{}}};
 a.subcurves={{1,{0,2,192,128,1,{2,3}},{}},{2,{2,1,448,128,2,{4,5}},{}}};
 auto m=a.models[0].value;auto m1=m,m2=m;m1.subcurves={1};m2.subcurves={2};m1.flags=0x21;m2.flags=0x11;m1.line=0;m2.line=1;m1.crosspoints={-1,0};m2.crosspoints={1,-1};m1.scalars={0,128,385,129,-1,127,386,130};m2.scalars={384,128,513,129,382,126,515,131};a.models={{1,m1,{}},{2,m2,{}}};
 VectorCrosspoint p0,p1;p0.words={1,1,0x3f800000,0x3f800000,384,126,0,0,384,128,0,0,384,129};p1.words={1,1,0,0,384,129,0,0,384,128,0,0,384,126};a.crosspoints={{0,p0,{}},{1,p1,{}}};
 a.lines[0].value.members={{1,0}};a.lines[0].value.archived_bounds={-1,127,386,130};auto l=a.lines[0].value;l.members={{2,0}};l.color=0xffff56789abcdef0ull;l.archived_bounds={382,126,515,131};a.lines.push_back({1,l,{}});a.high_water={2,5,2,2,1,1};d.layers[0].specific=encode_vector_line_archive(a);
 Writer top,lines,p;lcol_oracle::refs(top,{0,1,2});lcol_oracle::refs(top,{1,2});top.u8(0xa1);lcol_oracle::refs(lines,{0,1});lines.u8(0xb2);p.section(top.data);p.section(lines.data);p.u8(0xc3);d.layers[0].planes[0].specific=p.data;return d;
}
inline DocumentData sided(int depth,int selector,bool after){auto d=decode_cel(retas_test::vector_paint_fixture(depth));auto a=decode_vector_paint_archive(d.layers[0]);auto primitive=decode_cel(lcol_oracle::fixture(depth,selector,after));a.base=decode_vector_line_archive(primitive.layers[0]);a.base.layer_suffix.clear();
 for(auto& m:a.base.models){m.value.target_kinds={0,1};m.value.targets={0,0};}
 if(after)for(auto& l:a.base.lines)if(l.index==1)l.value.color=0xffff56789abcdef0ull;
 a.loops[0].value.members=after?std::vector<VectorLineMember>{{3,0},{0,0},{1,0}}:std::vector<VectorLineMember>{{0,0}};
 a.regions[0].value.outer.members=after?std::vector<VectorLineMember>{{1,1},{0,1},{3,1}}:std::vector<VectorLineMember>{{0,1}};
 a.loops[0].value.archived_bounds={-10,100,600,180};a.regions[0].value.outer.archived_bounds={-20,90,700,190};
 a.border.vertices=after?std::vector<int>{0,1,2,3}:std::vector<int>{0,1};a.border.models=after?std::vector<int>{1,0,3}:std::vector<int>{0};
 d.layers[0].specific=encode_vector_paint_archive(a);auto plane=primitive.layers[0].planes[0];plane.family=0x21120001;Writer list;lcol_oracle::refs(list,after?std::vector<int>{2,0,1}:std::vector<int>{0});list.u8(0xc3);plane.specific=list.data;d.layers[0].planes.push_back(plane);d.layers[0].current_plane=1;return d;
}
}
