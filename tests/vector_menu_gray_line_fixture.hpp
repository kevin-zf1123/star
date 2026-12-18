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
enum class Owner {Vert2121,Vert2122,PaintPure,SelectPure,Temp2121,Temp2122,PaintVert2121,PaintVert2122,SelectVert2121,SelectVert2122};
inline bool temp(Owner o){return o==Owner::Temp2121||o==Owner::Temp2122;}
inline bool paint_vert(Owner o){return o==Owner::PaintVert2121||o==Owner::PaintVert2122||o==Owner::SelectVert2121||o==Owner::SelectVert2122;}
inline bool painting(Owner o){return paint_vert(o)||o==Owner::PaintPure||o==Owner::SelectPure;}
inline bool select_owner(Owner o){return o==Owner::SelectPure||o==Owner::SelectVert2121||o==Owner::SelectVert2122;}
inline bool pure(Owner o){return o==Owner::PaintPure||o==Owner::SelectPure;}
inline unsigned alias(Owner o){return (o==Owner::Vert2122||o==Owner::Temp2122||o==Owner::PaintVert2122||o==Owner::SelectVert2122)?0x21220001u:pure(o)?0x21120001u:0x21210001u;}
inline void refs(Writer& w,const std::vector<int>& ids){w.i32(int(ids.size()));for(int id:ids)w.i32(id);}
inline Bytes members(const std::vector<VectorLineMember>& ids){Writer w;w.i32(int(ids.size()));for(auto m:ids){w.i32(m.model);w.i32(m.selector);}return w.data;}
inline Bytes vert_lists(const std::vector<int>& vv,const std::vector<int>& mm,const std::vector<int>& ll){Writer t,l,p;refs(t,vv);refs(t,mm);t.u8(0xa1);refs(l,ll);l.u8(0xb2);p.section(t.data);p.section(l.data);p.u8(0xc3);return p.data;}
inline Bytes pure_list(const std::vector<int>& ll){Writer p;refs(p,ll);p.u8(0xc3);return p.data;}

// Direct source: physical MC0,MC1,MC2,MC3, marks 0/1/1/0; all selectors1.
// Every span is horizontal and fixed-width16. Native5B7760's two incident
// rays use the equal-neighbor fallback, so all new lanes are sample kind1.
// Full native source/expected record envelopes are authored positionally.
inline Bytes direct_wire(int depth,bool after,std::uint64_t source_color=old_color,unsigned marker_mask=6){
    if(after&&marker_mask!=6)throw std::invalid_argument("Direct three-run literal expects marker pattern0/1/1/0");
    VectorWirePools pools;
    for(int id=0;id<5;++id){Writer v;v.i32(128+128*id);v.i32(128);refs(v,id==0?std::vector<int>{0}:id==4?std::vector<int>{3}:std::vector<int>{id-1,id});v.u8(0xa1+id);pools[0].push_back({id,v.data});}
    for(int id=0;id<4;++id){Writer s;for(int x:{id,id+1,192+128*id,128,id})s.i32(x);refs(s,{});s.u8(0xb1+id);pools[2].push_back({id,s.data});}
    const std::array<int,4> lc{1,2,2,3};
    const std::array<unsigned,4> endpoint_flags{0x20,0x10,0x20,0x10};
    const std::array<std::array<int,2>,4> cp{{{-1,0},{1,-1},{-1,2},{3,-1}}};
    for(int id=0;id<4;++id){Writer m;refs(m,{id});m.u32(3u|((marker_mask&(1u<<id))?0x10000u:0u)|(after?endpoint_flags[id]:0u));m.i32(after?lc[id]:0);for(int i=0;i<2;++i){m.i32(0);m.i32(-1);}for(int x:{128+128*id,128,257+128*id,129,111+128*id,111,274+128*id,146})m.i32(x);m.i32(after?cp[id][0]:-1);m.i32(after?cp[id][1]:-1);m.u8(0xc1+id);pools[3].push_back({id,m.data});}
    if(after)for(int id=0;id<4;++id){const int x=id<2?256:512;const bool start=id&1;Writer c;c.u32(1);c.u32(1);c.u32(start?0:0x3f800000);c.u32(start?0:0x3f800000);for(int q:{x,start?144:112,0,0,x,128,0,0,x,start?112:144})c.i32(q);pools[4].push_back({id,c.data});}
    const auto line=[&](int id,const std::vector<VectorLineMember>& mm,std::uint64_t color,std::array<int,4> b){Writer l;l.raw(members(mm));l.u32(0x41800000);l.u64(color);for(int x:b)l.i32(x);if(!after)l.u8(0xb3);pools[5].push_back({id,l.data});};
    if(after){line(1,{{0,1}},source_color,{111,111,274,146});line(2,{{1,1},{2,1}},gray_color,{239,111,530,146});line(3,{{3,1}},source_color,{495,111,658,146});}
    else line(0,{{0,1},{1,1},{2,1},{3,1}},source_color,{111,111,658,146});
    Writer h,b,owner;for(int x:{4,-1,3,3,after?3:-1,after?3:0})h.i32(x);h.u8(0xb4);b.raw(vector_pools(pools));b.u8(0xb5);owner.section(h.data);owner.section(b.data);owner.u8(0xb6);
    return vector_file(64,32,depth,0x22100000,0x21210001,owner.data,vert_lists({0,1,2,3,4},{0,1,2,3},after?std::vector<int>{1,2,3}:std::vector<int>{0}));
}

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
    auto line_doc=decode_cel(primitive);if(!painting(kind)){if(temp(kind))line_doc.layers[0].family=0x20000200;line_doc.layers[0].planes[0].family=alias(kind);line_doc.active_plane()->common.flags[3]=1;if(after){auto a=decode_vector_line_archive(line_doc.layers[0]);if(direct){line_doc.layers[0].runtime_vector_high_water[4]=3;line_doc.layers[0].runtime_vector_high_water[5]=3;}else for(unsigned i=0;i<6;++i)line_doc.layers[0].runtime_vector_high_water[i]=a.high_water[i];}return line_doc;}
    auto d=decode_cel(vector_paint_fixture(line_doc.layers[0].common.depth,select_owner(kind)?0x20800000:0x21200000,0,0,1,{},vector_material_nodes()));
    d.base=line_doc.base;auto& owner=d.layers[0];owner.common.width=64;owner.common.height=32;auto a=decode_vector_paint_archive(owner);auto l=decode_vector_line_archive(line_doc.layers[0]);
    //The Gray fixture needs valid typed-history leaves and an unmarked
    //unrelated Face. MC marks below remain the operation's actual input.
    for(auto& face:a.faces)face.value.flags&=~0x10000000u;
    a.border.vertices={0,1,2,3};
    for(auto v:l.vertices){v.index+=4;for(int& id:v.value.subcurves)id+=4;a.base.vertices.push_back(v);a.border.vertices.push_back(v.index);}
    a.base.scales=l.scales;
    for(auto s:l.subcurves){s.index+=4;s.value.vertex_a+=4;s.value.vertex_b+=4;s.value.model+=1;a.base.subcurves.push_back(s);}
    for(auto m:l.models){m.index+=1;for(int& id:m.value.subcurves)id+=4;a.base.models.push_back(m);}
    a.base.crosspoints=l.crosspoints;a.base.lines=l.lines;for(auto& lc:a.base.lines)for(auto& m:lc.value.members)m.model+=1;
    const auto top=vector_line_plane_topology(line_doc.layers[0].planes[0]);for(int id:top.models)a.border.models.push_back(id+1);
    a.base.high_water={l.high_water[0]+4,l.high_water[1],l.high_water[2]+4,l.high_water[3]+1,l.high_water[4],l.high_water[5]};
    auto p=line_doc.layers[0].planes[0];p.common.flags[3]=1;
    if(paint_vert(kind)){
        // Vert children own their private topology. The closed Face retains
        // its original Border lists; all indices/tails are independent data.
        std::erase_if(a.border.vertices,[](int id){return id>=4;});std::erase_if(a.border.models,[](int id){return id>=1;});
        auto vertices=top.vertices,models=top.models;for(int& id:vertices)id+=4;for(int& id:models)id+=1;p.family=alias(kind);p.specific=vert_lists(vertices,models,vector_line_plane_references(line_doc.layers[0].planes[0]));
    }else{p.family=0x21120001;p.specific=pure_list(vector_line_plane_references(line_doc.layers[0].planes[0]));}
    owner.specific=encode_vector_paint_archive(a);owner.planes.push_back(p);owner.current_plane=1;
    if(after){if(direct){owner.runtime_vector_high_water[4]=3;owner.runtime_vector_high_water[5]=3;}else for(unsigned i=0;i<6;++i)owner.runtime_vector_high_water[i]=a.base.high_water[i];}return d;
}
inline DocumentData direct(int depth,Owner o,bool after,std::uint64_t color=old_color,unsigned marks=6){return owner_fixture(direct_wire(depth,after,color,marks),o,true,after);}
inline DocumentData spatial(int depth,Owner o,int selector,bool after,bool mask,std::uint64_t color=old_color){return owner_fixture(spatial_wire(depth,selector,after,mask,color),o,false,after);}
inline DocumentData no_selected(int depth,Owner o,bool after){auto d=owner_fixture(no_selected_wire(depth,after),o,false,false);if(after){d.layers[0].runtime_vector_high_water[3]=painting(o)?3:2;d.layers[0].runtime_vector_high_water[4]=1;}return d;}
inline DocumentData spatial_full(int depth,Owner o,int selector,bool after,std::uint64_t color=old_color){
    auto primitive=decode_cel(spatial_wire(depth,selector,false,false,color));
    if(after){auto a=decode_vector_line_archive(primitive.layers[0]);a.models[0].value.line=1;a.lines[0].index=1;a.lines[0].value.color=gray_color;a.lines[0].suffix.clear();a.high_water[5]=1;primitive.layers[0].specific=encode_vector_line_archive(a);primitive.layers[0].planes[0].specific=vert_lists({0,1},{0},{1});}
    auto d=owner_fixture(encode_cel(primitive),o,false,false);if(after)d.layers[0].runtime_vector_high_water[5]=1;return d;
}

// Forceall and app0x20 bypass do not reconstruct any topology or cache.
inline DocumentData color_only(DocumentData d){if(d.layers[0].family==0x21200000||d.layers[0].family==0x20800000){auto a=decode_vector_paint_archive(d.layers[0]);a.base.lines[0].value.color=gray_color;d.layers[0].specific=encode_vector_paint_archive(a);}else{auto a=decode_vector_line_archive(d.layers[0]);a.lines[0].value.color=gray_color;d.layers[0].specific=encode_vector_line_archive(a);}return d;}
// An independent loaded Pure sibling: explicit sparse identities, green
// Color64 and preserved tails. The active Vert source/expected graphs above
// never run an editing kernel to construct this sibling or its expected H.
inline DocumentData temp_pure_sibling(DocumentData d,unsigned alias,bool hidden){
    auto& owner=d.layers[0];if(owner.family!=0x20000200)throw std::invalid_argument("Temp sibling literal requires its six-pool owner");
    auto a=decode_vector_line_archive(owner);a.vertices.push_back({20,{64,320,{20}},{0xe1}});a.vertices.push_back({21,{192,320,{20}},{0xe2}});a.subcurves.push_back({20,{20,21,128,320,9,{}},{0xe3}});
    VectorModelCurve model;model.subcurves={20};model.flags=3;model.line=9;model.targets={-1,-1};model.crosspoints={-1,-1};model.scalars={64,320,193,321,48,304,209,337};a.models.push_back({9,model,{0xe4}});
    VectorLine line;line.members={{9,1}};line.half_width_bits=0x41800000;line.color=0xffff0000ffff0000ull;line.archived_bounds={48,304,209,337};a.lines.push_back({9,line,{0xe5}});
    for(auto [pool,high]:std::array<std::pair<unsigned,int>,4>{{{0,21},{2,20},{3,9},{5,9}}}){a.high_water[pool]=std::max(a.high_water[pool],high);if(owner.runtime_vector_high_water[pool])owner.runtime_vector_high_water[pool]=std::max(*owner.runtime_vector_high_water[pool],high);}
    auto pure=*d.active_plane();pure.family=alias;pure.specific=pure_list({9});pure.suffix={0xe6};pure.common.flags[1]=hidden?0:1;owner.planes.push_back(pure);owner.specific=encode_vector_line_archive(a);return d;
}
// Generic646B00 Full literals: retire LC only, preserving every geometry,
// descriptor, cache, flag and suffix. Sparse slots0/9 have lowest-free1, so
// retiring0 then9 leaves H9; a retained live H12 stays12.
inline DocumentData temp_pure_full(int depth,unsigned alias,unsigned sibling_alias,int variant,bool after,bool warm=false){
    auto d=temp_pure_sibling(direct(depth,Owner::Temp2121,false),sibling_alias,false);auto& owner=d.layers[0];owner.planes[0].family=alias;owner.planes[0].specific=pure_list(variant==5?std::vector<int>{}:std::vector<int>{0});
    owner.planes[0].common.flags[2]=variant!=2&&variant!=3;owner.planes[1].common.flags[2]=variant==1||variant==2;owner.planes[0].common.flags[0]=owner.planes[1].common.flags[0]=1;
    auto a=decode_vector_line_archive(owner);a.lines[0].value.color=0xffff00000000ffffull;
    if(variant==4){a.lines[0].value.members.clear();for(auto& m:a.models)if(m.index!=9)m.value.line=-1;}
    if(variant==6)a.lines[0].value.members.push_back({0,1});
    if(variant==7)a.lines[0].value.archived_bounds={-31,-15,30,14};
    if(warm)owner.runtime_vector_high_water[5]=12;
    if(after&&variant!=3&&variant!=5){
        const bool first=variant!=2,second=variant==1||variant==2;
        for(auto& m:a.models)if((first&&m.index!=9)||(second&&m.index==9))m.value.line=-1;
        std::erase_if(a.lines,[&](const auto& line){return (first&&line.index==0)||(second&&line.index==9);});
        if(first)owner.planes[0].specific=pure_list({});if(second)owner.planes[1].specific=pure_list({});a.high_water[5]=warm?12:9;owner.runtime_vector_high_water[5]=warm?12:9;
    }
    owner.specific=encode_vector_line_archive(a);return d;
}
// Mixed Full1 has no selected Vert: it never enters Vert reset/history.
// The retained Vert may own the Pure geometry or share its endpoint.
inline DocumentData temp_pure_mixed_full(int depth,unsigned pure_alias,unsigned vert_alias,int gate,int topology,int variant,bool reverse,bool current_vert,bool after,bool warm=false){
    auto d=temp_pure_full(depth,pure_alias,0x21120001,variant,after,warm);auto& owner=d.layers[0];auto& sibling=owner.planes[1];sibling.family=vert_alias;sibling.common.flags[1]=gate!=0;sibling.common.flags[2]=gate!=1;sibling.common.flags[3]=gate!=2;
    std::vector<int> vv{20,21},mm{9};auto a=decode_vector_line_archive(owner);
    if(topology==1){a.subcurves.back().value.vertex_a=4;a.vertices[4].value.subcurves.push_back(20);std::erase_if(a.vertices,[](const auto& v){return v.index==20;});vv={4,21};}
    if(topology==2){vv={0,1,2,3,4,20,21};mm={0,1,2,3,9};}
    sibling.specific=vert_lists(vv,mm,{9});owner.specific=encode_vector_line_archive(a);
    if(reverse)std::swap(owner.planes[0],owner.planes[1]);owner.current_plane=current_vert?(reverse?0:1):(reverse?1:0);return d;
}
inline RegionSelection actual_mask(SelectionLayerState state=SelectionLayerState::Mask){auto m=std::make_shared<BinaryMask>(64,32);for(int y=7;y<9;++y)for(int x=8;x<16;++x)m->set(x,y);RegionSelection s;s.state=state;s.bounds={8,7,8,2};s.carrier_size={64,32};s.mask=std::move(m);return s;}
inline RegionSelection rectangle(SelectionLayerState state=SelectionLayerState::Rectangle){auto s=rectangle_selection({8,7,8,2},{},{64,32});s.state=state;return s;}
constexpr VectorBounds direct_changed{239,111,530,146};
constexpr VectorBounds direct_context{111,111,658,146};
constexpr Rect direct_redraw{12,4,23,7};
constexpr VectorBounds rectangle_changed{127,126,258,130};
constexpr VectorBounds mask_changed{125,126,259,130};
constexpr VectorBounds spatial_context{-2,126,515,131};
constexpr Rect spatial_redraw{5,5,13,5};
constexpr VectorBounds no_selected_context{-3,-5,42,42};
}
