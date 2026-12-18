#pragma once
#include "retas/document.hpp"
#include "retas/vector_geometry.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/fill.hpp"
#include <array>
#include <vector>

// Independent native contract literals. No editor, event/split materializer,
// cache rebuild or eraser implementation generates any expected record.
namespace ordinary_vert_clear_oracle {
using namespace retas;
using Pools=std::array<std::vector<std::pair<int,Bytes>>,6>;
inline void refs(Writer& w,std::initializer_list<int> v){w.i32(int(v.size()));for(int id:v)w.i32(id);}
inline void record(Pools& p,unsigned pool,int id,const Writer& value){p[pool].push_back({id,value.data});}
inline Bytes plane(std::initializer_list<int> v,std::initializer_list<int> m,std::initializer_list<int> l){Writer t,c,o;refs(t,v);refs(t,m);t.u8(0xa1);refs(c,l);c.u8(0xb2);o.section(t.data);o.section(c.data);o.u8(0xc3);return o.data;}
inline Bytes archive(const Pools& pools,std::array<int,6> h){Writer header,body,out;for(int v:h)header.i32(v);header.u8(0xb4);for(const auto& pool:pools){Writer p;for(const auto& [id,b]:pool){p.i32(id);p.section(b);}body.section(p.data);}body.u8(0xb5);out.section(header.data);out.section(body.data);out.u8(0xb6);return out.data;}
inline DocumentData document(int depth,unsigned root,unsigned alias,const Bytes& graph,const Bytes& primary,const std::optional<Bytes>& hidden={},std::optional<std::array<int,6>> warm={}){
    auto d=make_document(64,32,depth,144);d.preview={0xca,0xfe};d.base.suffix={0x92};d.layer_suffix={0x96};d.trailing={0x97};auto& l=d.layers[0];l.family=root;l.common.flags={0,1,1,1,0};l.common.name={0x81,0x40,0x0d,0xfe};l.common.suffix={0x91};l.suffix={0x95};l.plane_suffix={0x94};l.specific=graph;
    Plane p;p.family=alias;p.common=l.common;p.common.width=p.common.height=p.common.depth=0;p.common.resolution=2304;p.common.color=0xffff000000000000ull;p.common.x=123;p.common.y=-321;p.suffix={0x93};p.specific=primary;l.planes={p};l.current_plane=0;
    if(hidden){p.common.runtime_identity=next_element_identity();p.common.flags[1]=0;p.common.flags[2]=1;p.common.name={0xe4,0xbb,0x84};p.suffix={0x9a};p.specific=*hidden;l.planes.push_back(p);}if(warm)for(unsigned i=0;i<6;++i)l.runtime_vector_high_water[i]=(*warm)[i];return d;
}

// MC0 has two SCs, geometric V2->V1->V0, physical plane vertices2,1,0.
// Head CP1 is released before tail CP0. Width slots and SC slots release
// ascending. Native V deletion2,0,1 yields H1 (cursor gates every H decrement).
// The hidden sibling owns an independent marked MC1/LC1, never executed.
inline DocumentData whole(int depth,unsigned root,unsigned alias,int selector,bool after,bool hidden,bool marked=true){
    Pools pools;
    if(!after){
        for(int id=0;id<3;++id){Writer v;v.i32(96-32*id);v.i32(64);if(id==0)refs(v,{1});else if(id==1)refs(v,{0,1});else refs(v,{0});v.u8(0xd0+id);record(pools,0,id,v);}
        for(int id=0;id<4;++id){Writer s;s.u32(0x3f800000);s.u32((id&1)?0x3f800000:0);s.u8(0xe0+id);record(pools,1,id,s);}
        for(int id=0;id<2;++id){Writer s;for(int v:{2-id,1-id,48+32*id,64,0})s.i32(v);if(id==0)refs(s,{0,1});else refs(s,{2,3});s.u8(0xf0+id);record(pools,2,id,s);}
        Writer m;refs(m,{0,1});m.u32(0x31u|(marked?0x10000u:0));m.i32(0);for(int i=0;i<2;++i){m.i32(0);m.i32(-1);}for(int v:{32,64,97,65,15,47,114,82,1,0})m.i32(v);m.u8(0xa8);record(pools,3,0,m);
        for(int id=0;id<2;++id){Writer c;const unsigned x=id==0?96:32;for(unsigned v:std::array<unsigned,14>{0,0,0x7fc12345,0xffc12345,x,64,0,0,0,0,0,0,x,64})c.u32(v);c.u8(0xc8+id);record(pools,4,id,c);}
        Writer l;refs(l,{0});l.i32(selector);l.u32(0x41800000);l.u64(0);for(int v:{15,47,114,82})l.i32(v);l.u8(0xd8);record(pools,5,0,l);
    }
    if(hidden){
        for(int id:{3,4}){Writer v;v.i32(id==3?256:384);v.i32(256);refs(v,{2});v.u8(0xd0+id);record(pools,0,id,v);}
        Writer s;for(int v:{3,4,320,256,1})s.i32(v);refs(s,{});s.u8(0xf2);record(pools,2,2,s);
        Writer m;refs(m,{2});m.u32(0x10003);m.i32(1);for(int i=0;i<2;++i){m.i32(0);m.i32(-1);}for(int v:{256,256,385,257,239,239,402,274,-1,-1})m.i32(v);m.u8(0xa9);record(pools,3,1,m);
        Writer l;refs(l,{1});l.i32(1);l.u32(0x41800000);l.u64(0);for(int v:{239,239,402,274})l.i32(v);l.u8(0xd9);record(pools,5,1,l);
    }
    const std::array<int,6> h=hidden?(after?std::array<int,6>{4,3,2,1,-1,1}:std::array<int,6>{4,3,2,1,1,1}):(after?std::array<int,6>{1,3,1,-1,-1,-1}:std::array<int,6>{2,3,1,0,1,0});
    const auto active=after?plane({},{},{}):plane({2,1,0},{0},{0});return document(depth,root,alias,archive(pools,h),active,hidden?std::optional<Bytes>(plane({4,3},{1},{1})):std::optional<Bytes>{},after?std::optional<std::array<int,6>>(h):std::optional<std::array<int,6>>{});
}

// Actual state2/mask3/4: one linear variable-width MC0 x0..512,y128.
// Scope x128..256 removes its middle. Keep LC1/MC2(V4,5,SC2,N4,5,CP4)
// and LC2/MC4(V6,7,SC4,N8,9,CP5), all newly copied selectors1.
// The original materialized MCs1,0,3 are deep released only after copying.
inline DocumentData point_partial(int depth,unsigned root,unsigned alias,bool after,bool mask){
    Pools p;
    if(after){
        for(auto r:std::array<std::array<int,4>,4>{{{4,0,128,2},{5,128,128,2},{6,256,128,4},{7,512,128,4}}}){Writer v;v.i32(r[1]);v.i32(r[2]);refs(v,{r[3]});record(p,0,r[0],v);}
        for(auto r:std::array<std::array<unsigned,3>,4>{{{4,0,0x3f800000},{5,0x3f800000,0x3fa00000},{8,0,0x3fc00000},{9,0x3f800000,0x40000000}}}){Writer n;n.u32(r[2]);n.u32(r[1]);record(p,1,int(r[0]),n);}
        for(auto r:std::array<std::array<int,7>,2>{{{2,4,5,64,2,4,5},{4,6,7,384,4,8,9}}}){Writer s;for(int v:{r[1],r[2],r[3],128,r[4]})s.i32(v);refs(s,{r[5],r[6]});record(p,2,r[0],s);}
        for(int id:{2,4}){Writer m;refs(m,{id});m.u32(id==2?0x21:0x11);m.i32(id==2?1:2);for(int i=0;i<2;++i){m.i32(0);m.i32(-1);}for(int v:id==2?(mask?std::array<int,8>{0,128,129,129,-1,126,131,130}:std::array<int,8>{0,128,129,129,-1,126,130,130}):(mask?std::array<int,8>{256,128,513,129,253,126,515,131}:std::array<int,8>{256,128,513,129,254,126,515,131}))m.i32(v);m.i32(id==2?-1:5);m.i32(id==2?4:-1);record(p,3,id,m);}
        const std::array<std::array<unsigned,14>,2> rectangle_cp{{{1,1,0x3f800000,0x3f800000,128,126,0,0,128,128,0,0,128,129},{1,1,0,0,256,129,0,0,256,128,0,0,256,126}}};
        const std::array<std::array<unsigned,14>,2> mask_cp{{{3,1,0,1065069437u,130,126,0,0,128,128,0,0,125,129},{1,3,1009141473u,0,258,129,0,0,256,128,0,0,253,126}}};
        for(int id:{4,5}){Writer c;for(unsigned v:(mask?mask_cp:rectangle_cp)[id-4])c.u32(v);record(p,4,id,c);}
        for(int id:{1,2}){Writer l;refs(l,{id==1?2:4});l.i32(1);l.u32(0x3f800000);l.u64(0);for(int v:id==1?(mask?std::array<int,4>{-1,126,131,130}:std::array<int,4>{-1,126,130,130}):(mask?std::array<int,4>{253,126,515,131}:std::array<int,4>{254,126,515,131}))l.i32(v);record(p,5,id,l);}
    }else{
        for(int id:{0,1}){Writer v;v.i32(id?512:0);v.i32(128);refs(v,{0});v.u8(0xa1+id);record(p,0,id,v);}
        for(int id:{0,1}){Writer n;n.u32(id?0x40000000:0x3f800000);n.u32(id?0x3f800000:0);n.u8(0xe1+id);record(p,1,id,n);}
        Writer s;for(int v:{0,1,256,128,0})s.i32(v);refs(s,{0,1});s.u8(0xb1);record(p,2,0,s);
        Writer m;refs(m,{0});m.u32(1);m.i32(0);for(int i=0;i<2;++i){m.i32(0);m.i32(-1);}for(int v:{0,128,513,129,-2,126,515,131,-1,-1})m.i32(v);m.u8(0xb2);record(p,3,0,m);
        Writer l;refs(l,{0});l.i32(1);l.u32(0x3f800000);l.u64(0);for(int v:{-2,126,515,131})l.i32(v);l.u8(0xb3);record(p,5,0,l);
    }
    const auto h=after?std::array<int,6>{7,9,4,4,5,2}:std::array<int,6>{1,1,0,0,-1,0};return document(depth,root,alias,archive(p,h),after?plane({4,5,6,7},{2,4},{1,2}):plane({0,1},{0},{0}),{},after?std::optional<std::array<int,6>>(h):std::optional<std::array<int,6>>{});
}
inline RegionSelection rectangle(){return rectangle_selection({8,7,8,2},{},{64,32});}
inline RegionSelection actual_mask(SelectionLayerState state){auto m=std::make_shared<BinaryMask>(64,32);for(int y=7;y<9;++y)for(int x=8;x<16;++x)m->set(x,y);RegionSelection s;s.state=state;s.bounds={8,7,8,2};s.carrier_size={64,32};s.mask=std::move(m);return s;}
struct Expectation {bool bool_result,storage_changed,history_required;unsigned erased_lines;VectorBounds immediate,context;Rect damage;};
constexpr Expectation marked_cleared0{true,true,false,1,{15,47,114,82},{15,47,114,82},{0,2,8,4}};
constexpr Expectation marked_actual2{true,true,true,1,{15,47,114,82},{15,47,114,82},{0,2,8,4}};
constexpr Expectation point_actual2_3_4{true,true,true,1,{-2,126,515,131},{-2,126,515,131},{-1,7,34,2}};
constexpr Expectation no_match_actual2_3_4{false,false,true,0,{},{},{}};
constexpr Expectation contain_fail_partial_actual2_3_4{false,false,true,0,{},{},{}};
constexpr Expectation no_child_scope_cleared0{false,false,false,0,{},{},{}};

// Two physical MCs share V1 in one LC. Only the SECOND MC is marked.
// MC0 releases V2 and retains shared V1; MC1 then releases V1 before V0.
// Thus native Vertex H becomes -1, unlike the one-MC whole fixture's H1.
inline DocumentData two_model_whole(bool after){
    auto d=whole(64,0x22100000,0x21210001,1,false,false,false);
    if(after){
        const std::array<int,6> h{-1,3,1,1,-1,-1};
        d.layers[0].specific=archive(Pools{},h);d.layers[0].planes[0].specific=plane({},{},{});
        for(unsigned i=0;i<6;++i)d.layers[0].runtime_vector_high_water[i]=h[i];
        return d;
    }
    auto a=decode_vector_line_archive(d.layers[0]);
    auto second=a.models[0];second.index=1;second.value.subcurves={1};second.value.flags=0x10021;
    second.value.crosspoints={-1,0};second.suffix={0xa9};
    a.models[0].value.subcurves={0};a.models[0].value.flags=0x11;a.models[0].value.crosspoints={1,-1};
    a.models.push_back(second);a.subcurves[1].value.model=1;a.lines[0].value.members={{0,1},{1,1}};
    a.high_water[3]=1;d.layers[0].specific=encode_vector_line_archive(a);
    d.layers[0].planes[0].specific=plane({2,1,0},{0,1},{0});return d;
}
}

#include "retas/document.hpp"
#include "retas/vector_geometry.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/fill.hpp"
#include <array>
#include <vector>

// Full positional source/want literals, never manufactured by a production
// edit, event, splitter, eraser, copier or cache-rebuild function.
namespace ordinary_vert_clear_reverse_oracle {
using namespace retas;
using Pools=std::array<std::vector<std::pair<int,Bytes>>,6>;
inline void refs(Writer& w,std::initializer_list<int> ids){w.i32(int(ids.size()));for(int id:ids)w.i32(id);}
inline void record(Pools& p,unsigned kind,int id,const Writer& payload){p[kind].push_back({id,payload.data});}
inline Bytes owner(const Pools& pools,std::array<int,6> h){Writer a,b,out;for(int id:h)a.i32(id);a.u8(0xb4);for(const auto& pool:pools){Writer p;for(const auto& [id,v]:pool){p.i32(id);p.section(v);}b.section(p.data);}b.u8(0xb5);out.section(a.data);out.section(b.data);out.u8(0xb6);return out.data;}
inline Bytes plane(bool after){Writer topology,lines,out;if(after){refs(topology,{4,5,6,7});refs(topology,{2,4});refs(lines,{1,2});}else{refs(topology,{0,1});refs(topology,{0});refs(lines,{0});}topology.u8(0xa1);lines.u8(0xb2);out.section(topology.data);out.section(lines.data);out.u8(0xc3);return out.data;}
inline DocumentData document(int depth,unsigned family,unsigned alias,Bytes graph,Bytes lists,bool after){auto d=make_document(64,32,depth,144);d.preview={0xca,0xfe};d.base.suffix={0x92};d.layer_suffix={0x96};d.trailing={0x97};auto& l=d.layers[0];l.family=family;l.common.flags={0,1,1,1,0};l.common.name={0x81,0x40,0x0d,0xfe};l.common.suffix={0x91};l.suffix={0x95};l.plane_suffix={0x94};l.specific=std::move(graph);Plane p;p.family=alias;p.common=l.common;p.common.width=p.common.height=p.common.depth=0;p.common.resolution=2304;p.common.color=0xffff000000000000ull;p.common.x=123;p.common.y=-321;p.suffix={0x93};p.specific=std::move(lists);l.planes={p};l.current_plane=0;if(after){const std::array<int,6> h{7,9,4,4,5,2};for(unsigned i=0;i<6;++i)l.runtime_vector_high_water[i]=h[i];}return d;}

// Source MC0 traverses physically x0->512. Source LC0 selector0 traverses it
// logically x512->0. Events remain in MC physical order, t1/4 then t1/2.
// Processing NewMCInfo in reverse order clones the right kept run first,
// as MC2/LC1 x512->256, then left as MC4/LC2 x128->0. New selectors are1.
// Original source chain MC1,0,3 deep-releases only after both kept copies.
inline DocumentData literal(int depth,unsigned family,unsigned alias,bool after,bool mask){
    Pools p;
    if(!after){
        for(int id:{0,1}){Writer v;v.i32(id?512:0);v.i32(128);refs(v,{0});v.u8(0xa1+id);record(p,0,id,v);}
        for(int id:{0,1}){Writer n;n.u32(id?0x40000000:0x3f800000);n.u32(id?0x3f800000:0);n.u8(0xe1+id);record(p,1,id,n);}
        Writer s;for(int v:{0,1,256,128,0})s.i32(v);refs(s,{0,1});s.u8(0xb1);record(p,2,0,s);
        Writer m;refs(m,{0});m.u32(1);m.i32(0);for(int i=0;i<2;++i){m.i32(0);m.i32(-1);}for(int v:{0,128,513,129,-2,126,515,131,-1,-1})m.i32(v);m.u8(0xb2);record(p,3,0,m);
        Writer l;refs(l,{0});l.i32(0);l.u32(0x3f800000);l.u64(0);for(int v:{-2,126,515,131})l.i32(v);l.u8(0xb3);record(p,5,0,l);
    }else{
        for(auto r:std::array<std::array<int,4>,4>{{{4,512,128,2},{5,256,128,2},{6,128,128,4},{7,0,128,4}}}){Writer v;v.i32(r[1]);v.i32(r[2]);refs(v,{r[3]});record(p,0,r[0],v);}
        //5A7F00 copies source width nodes into fresh IDs.5A5AC0(0) exchanges
        //payloads and applies Float32 1-t without reversing those linked IDs.
        for(auto r:std::array<std::array<unsigned,3>,4>{{{4,0,0x40000000},{5,0x3f800000,0x3fc00000},{8,0,0x3fa00000},{9,0x3f800000,0x3f800000}}}){Writer n;n.u32(r[2]);n.u32(r[1]);record(p,1,int(r[0]),n);}
        for(auto r:std::array<std::array<int,7>,2>{{{2,4,5,384,2,4,5},{4,6,7,64,4,8,9}}}){Writer s;for(int v:{r[1],r[2],r[3],128,r[4]})s.i32(v);refs(s,{r[5],r[6]});record(p,2,r[0],s);}
        const std::array<int,8> right=mask?std::array<int,8>{256,128,513,129,253,126,515,131}:std::array<int,8>{256,128,513,129,254,126,515,131};
        const std::array<int,8> left=mask?std::array<int,8>{0,128,129,129,-1,126,131,130}:std::array<int,8>{0,128,129,129,-1,126,130,130};
        for(int id:{2,4}){Writer m;refs(m,{id});m.u32(id==2?0x21:0x11);m.i32(id==2?1:2);for(int i=0;i<2;++i){m.i32(0);m.i32(-1);}for(int v:id==2?right:left)m.i32(v);m.i32(id==2?-1:5);m.i32(id==2?4:-1);record(p,3,id,m);}
        //Retained original CP3(head) becomes copied MC2 tail CP4. Original
        //CP0(tail) becomes MC4 head CP5.5D0400 leaves point/kind lanes in
        //place; only kind1 F32 scalars are complemented. Kind3 unused scalar0.
        constexpr std::array<std::array<unsigned,14>,2> rectangle_cp{{{1,1,0x3f800000,0x3f800000,256,129,0,0,256,128,0,0,256,126},{1,1,0,0,128,126,0,0,128,128,0,0,128,129}}};
        constexpr std::array<std::array<unsigned,14>,2> mask_cp{{{1,3,1065182948u,0,258,129,0,0,256,128,0,0,253,126},{3,1,0,1015713888u,130,126,0,0,128,128,0,0,125,129}}};
        for(int id:{4,5}){Writer c;for(unsigned v:(mask?mask_cp:rectangle_cp)[id-4])c.u32(v);record(p,4,id,c);}
        for(int id:{1,2}){Writer l;refs(l,{id==1?2:4});l.i32(1);l.u32(0x3f800000);l.u64(0);const auto& box=id==1?right:left;for(int k=4;k<8;++k)l.i32(box[k]);record(p,5,id,l);}
    }
    return document(depth,family,alias,owner(p,after?std::array<int,6>{7,9,4,4,5,2}:std::array<int,6>{1,1,0,0,-1,0}),plane(after),after);
}
inline RegionSelection rectangle(){return rectangle_selection({8,7,8,2},{},{64,32});}
inline RegionSelection actual_mask(SelectionLayerState state){auto m=std::make_shared<BinaryMask>(64,32);for(int y=7;y<9;++y)for(int x=8;x<16;++x)m->set(x,y);RegionSelection s;s.state=state;s.bounds={8,7,8,2};s.carrier_size={64,32};s.mask=std::move(m);return s;}
constexpr VectorBounds immediate{-2,126,515,131},context{-2,126,515,131};
constexpr Rect damage{-1,7,34,2};
constexpr bool native_bool=true,storage_changed=true,history_required=true;
}
