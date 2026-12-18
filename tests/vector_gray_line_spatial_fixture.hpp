#pragma once
#include "vector_document_geometry_fixture.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/fill.hpp"
#include <map>

// Literal graph oracle only. No edit kernel, splitter, event collector or
// native-partition implementation is included or called to construct want.
namespace gray_line_oracle {
using namespace retas;
using namespace retas_test;
constexpr std::uint64_t old_color=0xfedcba9876543210ull;
constexpr std::uint64_t requested_color=0x123456789abcdef0ull;
constexpr std::uint64_t gray_color=0xffff56789abcdef0ull;
enum class Owner {Vert2121,Vert2122,PaintPure,SelectPure};
inline bool pure(Owner o){return o==Owner::PaintPure||o==Owner::SelectPure;}
inline unsigned alias(Owner o){return o==Owner::Vert2122?0x21220001u:pure(o)?0x21120001u:0x21210001u;}
inline void refs(Writer& w,const std::vector<int>& ids){w.i32(int(ids.size()));for(int id:ids)w.i32(id);}
inline Bytes members(const std::vector<VectorLineMember>& ids){Writer w;w.i32(int(ids.size()));for(auto m:ids){w.i32(m.model);w.i32(m.selector);}return w.data;}
inline Bytes vert_lists(const std::vector<int>& vv,const std::vector<int>& mm,const std::vector<int>& ll){Writer t,l,p;refs(t,vv);refs(t,mm);t.u8(0xa1);refs(l,ll);l.u8(0xb2);p.section(t.data);p.section(l.data);p.u8(0xc3);return p.data;}
inline Bytes pure_list(const std::vector<int>& ll){Writer p;refs(p,ll);p.u8(0xc3);return p.data;}

// Spatial source/expected: original variable-width MC0, x0..512,y128,
// width1..2; two original-SC events at t1/4 and t1/2. These literals are
// independently justified by5D7E90/5D6DB0/5C8660 and historical hand-authored
// tests/vector_line_color_cut_fixture.hpp, not produced by that editor.
constexpr std::array<std::array<unsigned,14>,4> mask_cp{{
    {3,1,0,1065069437u,130,126,0,0,128,128,0,0,125,129},
    {3,1,0,1008730112u,125,129,0,0,128,128,0,0,129,126},
    {1,3,1065012681u,0,253,126,0,0,256,128,0,0,258,129},
    {1,3,1009141473u,0,258,129,0,0,256,128,0,0,253,126}
}};
inline Bytes spatial_wire(int depth,int selector,bool after,bool actual_mask,std::uint64_t source_color=old_color){
    VectorWirePools pools;
    const std::vector<std::array<int,3>> vv=after?std::vector<std::array<int,3>>{{0,0,128},{1,512,128},{2,128,128},{3,256,128}}:std::vector<std::array<int,3>>{{0,0,128},{1,512,128}};
    for(auto v:vv){Writer w;w.i32(v[1]);w.i32(v[2]);refs(w,!after?std::vector<int>{0}:v[0]==0?std::vector<int>{1}:v[0]==1?std::vector<int>{3}:v[0]==2?std::vector<int>{1,0}:std::vector<int>{0,3});if(v[0]<2)w.u8(0xa1+v[0]);pools[0].push_back({v[0],w.data});}
    const std::vector<std::array<unsigned,3>> nn=after?std::vector<std::array<unsigned,3>>{{0,0,0x3fa00000},{1,0x3f800000,0x3fc00000},{2,0,0x3f800000},{3,0x3f800000,0x3fa00000},{6,0,0x3fc00000},{7,0x3f800000,0x40000000}}:std::vector<std::array<unsigned,3>>{{0,0,0x3f800000},{1,0x3f800000,0x40000000}};
    for(auto n:nn){Writer w;w.u32(n[2]);w.u32(n[1]);if(!after)w.u8(0xe1+n[0]);pools[1].push_back({int(n[0]),w.data});}
    const std::vector<std::array<int,6>> ss=after?std::vector<std::array<int,6>>{{0,2,3,192,0,0},{1,0,2,64,1,2},{3,3,1,384,3,6}}:std::vector<std::array<int,6>>{{0,0,1,256,0,0}};
    for(auto s:ss){Writer w;for(int x:{s[1],s[2],s[3],128,s[4]})w.i32(x);refs(w,{s[5],s[5]+1});if(!after)w.u8(0xb1);pools[2].push_back({s[0],w.data});}
    const std::map<int,std::array<int,8>> cache{{1,{0,128,129,129,-1,127,130,130}},{0,actual_mask?std::array<int,8>{128,128,257,129,125,126,259,130}:std::array<int,8>{128,128,257,129,127,126,258,130}},{3,{256,128,513,129,254,126,515,131}}};
    const std::map<int,std::array<int,2>> cp{{1,{-1,0}},{0,{1,2}},{3,{3,-1}}};
    const auto line_of=[&](int id){return id==0?1:id==1?(selector?0:2):(selector?2:0);};
    for(int id:after?std::vector<int>{0,1,3}:std::vector<int>{0}){Writer w;refs(w,{id});w.u32(after?(id==0?0x31:id==1?0x21:0x11):1);w.i32(after?line_of(id):0);for(int i=0;i<2;++i){w.i32(0);w.i32(-1);}if(after){for(int x:cache.at(id))w.i32(x);for(int x:cp.at(id))w.i32(x);}else{for(int x:{0,128,513,129,-2,126,515,131,-1,-1})w.i32(x);w.u8(0xb2);}pools[3].push_back({id,w.data});}
    if(after)for(int id=0;id<4;++id){Writer c;if(actual_mask){for(auto x:mask_cp[id])c.u32(x);}else{const int x=id<2?128:256;const bool start=id&1;c.u32(1);c.u32(1);c.u32(start?0:0x3f800000);c.u32(start?0:0x3f800000);for(int q:{x,start?129:126,0,0,x,128,0,0,x,start?126:129})c.i32(q);}pools[4].push_back({id,c.data});}
    for(int id:after?std::vector<int>{0,1,2}:std::vector<int>{0}){const int mc=id==1?0:id==0?(selector?1:3):(selector?3:1);Writer w;w.raw(members({{after?mc:0,selector}}));w.u32(0x3f800000);w.u64(after&&id==1?gray_color:source_color);if(after){const auto c=cache.at(mc);for(int j=4;j<8;++j)w.i32(c[j]);}else for(int x:{-2,126,515,131})w.i32(x);if(id==0)w.u8(0xb3);pools[5].push_back({id,w.data});}
    Writer h,b,owner;for(int x:after?std::vector<int>{3,7,3,3,3,2}:std::vector<int>{1,1,0,0,-1,0})h.i32(x);h.u8(0xb4);b.raw(vector_pools(pools));b.u8(0xb5);owner.section(h.data);owner.section(b.data);owner.u8(0xb6);
    return vector_file(64,32,depth,0x22100000,0x21210001,owner.data,vert_lists(after?std::vector<int>{0,1,2,3}:std::vector<int>{0,1},after?std::vector<int>{1,0,3}:std::vector<int>{0},after?std::vector<int>{2,0,1}:std::vector<int>{0}));
}

// Graph-ANY can admit an LC while all sampled portions collapse to native
// internal endpoint snaps: source MC0 becomes MC1/MC2 but selected LC count0.
// This is5EE550 BOOL0 with positive context and real topology/history.
inline Bytes no_selected_wire(int depth,bool after){
    VectorWirePools p;
    for(auto row:std::array<std::array<int,3>,3>{{{0,-2,-4},{1,18,16},{2,40,40}}}){Writer v;v.i32(row[1]);v.i32(row[2]);refs(v,row[0]==0?std::vector<int>{0}:row[0]==1?std::vector<int>{0,1}:std::vector<int>{1});if(row[0]<2)v.u8(0xa1+row[0]);p[0].push_back({row[0],v.data});}
    for(int id=0;id<2;++id){Writer n;n.u32(id?0x40000000:0x3f800000);n.u32(id?0x3f800000:0);n.u8(0xe1+id);p[1].push_back({id,n.data});}
    for(int id=0;id<2;++id){Writer s;for(int x:{id,id+1,id?29:8,id?28:6,after?id+1:0})s.i32(x);refs(s,id?std::vector<int>{}:std::vector<int>{0,1});s.u8(id?0xc1:0xb1);p[2].push_back({id,s.data});}
    for(int id:after?std::vector<int>{1,2}:std::vector<int>{0}){Writer m;refs(m,after?std::vector<int>{id-1}:std::vector<int>{0,1});m.u32(after?(id==1?0x23:0x13):3);m.i32(0);for(int i=0;i<2;++i){m.i32(0);m.i32(-1);}const std::vector<int> values=after?(id==1?std::vector<int>{-2,-4,19,17,-3,-5,20,18,-1,0}:std::vector<int>{18,16,41,41,17,15,42,42,1,-1}):std::vector<int>{-2,-4,41,41,-3,-5,42,42,-1,-1};for(int x:values)m.i32(x);if(!after)m.u8(0xb2);p[3].push_back({id,m.data});}
    constexpr std::array<std::array<unsigned,14>,2> cp{{{1,3,1064522786u,0,17,14,0,0,18,16,0,0,17,17},{1,3,1017528041u,0,17,17,0,0,18,16,0,0,17,14}}};if(after)for(int id=0;id<2;++id){Writer c;for(unsigned x:cp[id])c.u32(x);p[4].push_back({id,c.data});}
    Writer l;l.raw(members(after?std::vector<VectorLineMember>{{1,1},{2,1}}:std::vector<VectorLineMember>{{0,1}}));l.u32(0x3f800000);l.u64(old_color);for(int x:{-3,-5,42,42})l.i32(x);l.u8(0xb3);p[5].push_back({0,l.data});
    Writer h,b,o;for(int x:{2,1,1,after?2:0,after?1:-1,0})h.i32(x);h.u8(0xb4);b.raw(vector_pools(p));b.u8(0xb5);o.section(h.data);o.section(b.data);o.u8(0xb6);return vector_file(64,32,depth,0x22100000,0x21210001,o.data,vert_lists({0,1,2},after?std::vector<int>{1,2}:std::vector<int>{0},{0}));
}

// Put the literal open Line into an ordinary Paint/Select owner's existing
// closed Face/Border fixture. MC/SC/Vertex IDs move by fixed disjoint offsets;
// no graph edit is executed and the original Face/Loop records stay byte exact.
inline DocumentData owner_fixture(Bytes primitive,Owner kind,bool direct,bool after){
    auto line_doc=decode_cel(primitive);if(!pure(kind)){line_doc.layers[0].planes[0].family=alias(kind);line_doc.active_plane()->common.flags[3]=1;if(after){auto a=decode_vector_line_archive(line_doc.layers[0]);if(direct){line_doc.layers[0].runtime_vector_high_water[4]=3;line_doc.layers[0].runtime_vector_high_water[5]=3;}else for(unsigned i=0;i<6;++i)line_doc.layers[0].runtime_vector_high_water[i]=a.high_water[i];}return line_doc;}
    auto d=decode_cel(vector_paint_fixture(line_doc.layers[0].common.depth,pure(kind)&&kind==Owner::SelectPure?0x20800000:0x21200000));
    d.base=line_doc.base;auto& owner=d.layers[0];owner.common.width=64;owner.common.height=32;auto a=decode_vector_paint_archive(owner);auto l=decode_vector_line_archive(line_doc.layers[0]);
    for(auto v:l.vertices){v.index+=4;for(int& id:v.value.subcurves)id+=4;a.base.vertices.push_back(v);a.border.vertices.push_back(v.index);}
    a.base.scales=l.scales;
    for(auto s:l.subcurves){s.index+=4;s.value.vertex_a+=4;s.value.vertex_b+=4;s.value.model+=1;a.base.subcurves.push_back(s);}
    for(auto m:l.models){m.index+=1;for(int& id:m.value.subcurves)id+=4;a.base.models.push_back(m);}
    a.base.crosspoints=l.crosspoints;a.base.lines=l.lines;for(auto& lc:a.base.lines)for(auto& m:lc.value.members)m.model+=1;
    const auto top=vector_line_plane_topology(line_doc.layers[0].planes[0]);for(int id:top.models)a.border.models.push_back(id+1);
    a.base.high_water={l.high_water[0]+4,l.high_water[1],l.high_water[2]+4,l.high_water[3]+1,l.high_water[4],l.high_water[5]};
    owner.specific=encode_vector_paint_archive(a);auto p=line_doc.layers[0].planes[0];p.family=0x21120001;p.common.flags[3]=1;p.specific=pure_list(vector_line_plane_references(line_doc.layers[0].planes[0]));owner.planes.push_back(p);owner.current_plane=1;
    if(after){if(direct){owner.runtime_vector_high_water[4]=3;owner.runtime_vector_high_water[5]=3;}else for(unsigned i=0;i<6;++i)owner.runtime_vector_high_water[i]=a.base.high_water[i];}return d;
}
inline DocumentData spatial(int depth,Owner o,int selector,bool after,bool mask,std::uint64_t color=old_color){return owner_fixture(spatial_wire(depth,selector,after,mask,color),o,false,after);}
inline DocumentData no_selected(int depth,Owner o,bool after){auto d=owner_fixture(no_selected_wire(depth,after),o,false,false);if(after){d.layers[0].runtime_vector_high_water[3]=pure(o)?3:2;d.layers[0].runtime_vector_high_water[4]=1;}return d;}
inline DocumentData spatial_full(int depth,Owner o,int selector,bool after,std::uint64_t color=old_color){
    auto primitive=decode_cel(spatial_wire(depth,selector,false,false,color));
    if(after){auto a=decode_vector_line_archive(primitive.layers[0]);a.models[0].value.line=1;a.lines[0].index=1;a.lines[0].value.color=gray_color;a.lines[0].suffix.clear();a.high_water[5]=1;primitive.layers[0].specific=encode_vector_line_archive(a);primitive.layers[0].planes[0].specific=vert_lists({0,1},{0},{1});}
    auto d=owner_fixture(encode_cel(primitive),o,false,false);if(after)d.layers[0].runtime_vector_high_water[5]=1;return d;
}

inline RegionSelection actual_mask(SelectionLayerState state=SelectionLayerState::Mask){auto m=std::make_shared<BinaryMask>(64,32);for(int y=7;y<9;++y)for(int x=8;x<16;++x)m->set(x,y);RegionSelection s;s.state=state;s.bounds={8,7,8,2};s.carrier_size={64,32};s.mask=std::move(m);return s;}
inline RegionSelection rectangle(SelectionLayerState state=SelectionLayerState::Rectangle){auto s=rectangle_selection({8,7,8,2},{},{64,32});s.state=state;return s;}
constexpr VectorBounds rectangle_changed{127,126,258,130};
constexpr VectorBounds mask_changed{125,126,259,130};
constexpr VectorBounds spatial_context{-2,126,515,131};
constexpr Rect spatial_redraw{5,5,13,5};
constexpr VectorBounds no_selected_context{-3,-5,42,42};
}
