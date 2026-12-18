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

// Put the literal open Line into an ordinary Paint/Select owner's existing
// closed Face/Border fixture. MC/SC/Vertex IDs move by fixed disjoint offsets;
// no graph edit is executed and the original Face/Loop records stay byte exact.
inline DocumentData owner_fixture(DocumentData line_doc,Owner kind,bool direct,bool after){
    if(!pure(kind)){line_doc.layers[0].planes[0].family=alias(kind);line_doc.active_plane()->common.flags[3]=1;if(after){auto a=decode_vector_line_archive(line_doc.layers[0]);if(direct){line_doc.layers[0].runtime_vector_high_water[4]=3;line_doc.layers[0].runtime_vector_high_water[5]=3;}else for(unsigned i=0;i<6;++i)line_doc.layers[0].runtime_vector_high_water[i]=a.high_water[i];}return line_doc;}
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
inline DocumentData direct(int depth,Owner o,bool after,std::uint64_t color=old_color,unsigned marks=6){return owner_fixture(decode_cel(direct_wire(depth,after,color,marks)),o,true,after);}
// Independent one-run all-marked answer: native clone1 retires LC0 without
//creating CP or modifying the MC caches. No partition/editor is invoked.
inline DocumentData all_marked(int depth,Owner o,bool after){
    auto primitive=decode_cel(direct_wire(depth,false,old_color,15));
    if(after){auto a=decode_vector_line_archive(primitive.layers[0]);a.lines[0].index=1;a.lines[0].value.color=gray_color;a.lines[0].suffix.clear();a.high_water[5]=1;for(auto& m:a.models)m.value.line=1;primitive.layers[0].specific=encode_vector_line_archive(a);primitive.layers[0].planes[0].specific=vert_lists({0,1,2,3,4},{0,1,2,3},{1});}
    auto d=owner_fixture(std::move(primitive),o,false,false);if(after)d.layers[0].runtime_vector_high_water[5]=1;return d;
}
// Reverse all physical/logical member directions, with positional native
//endpoint descriptors. The three runs are [3],[2,1],[0] in that order.
inline DocumentData reversed(int depth,Owner o,bool after){
    auto primitive=decode_cel(direct_wire(depth,after));auto& l=primitive.layers[0];auto a=decode_vector_line_archive(l);
    if(!after)a.lines[0].value.members={{3,0},{2,0},{1,0},{0,0}};
    else{
        a.lines[0].value.members={{3,0}};a.lines[0].value.archived_bounds={495,111,658,146};
        a.lines[1].value.members={{2,0},{1,0}};
        a.lines[2].value.members={{0,0}};a.lines[2].value.archived_bounds={111,111,274,146};
        for(int id=0;id<4;++id){auto& m=a.models[std::size_t(id)].value;m.line=id==0?3:id==3?1:2;m.crosspoints=id&1?std::array<int,2>{3-id,-1}:std::array<int,2>{-1,3-id};}
        for(int id=0;id<4;++id){const int x=id<2?512:256;const bool start=(id&1)==0;auto& words=a.crosspoints[std::size_t(id)].value.words;words={1,1,start?0u:0x3f800000u,start?0u:0x3f800000u,unsigned(x),unsigned(start?144:112),0,0,unsigned(x),128,0,0,unsigned(x),unsigned(start?112:144)};}
    }
    l.specific=encode_vector_line_archive(a);return owner_fixture(std::move(primitive),o,true,after);
}
// A continuous logical chain with one physically reversed MC. The incoming
//selector0 repairs the previous MC's start (not its logical outgoing end).
inline DocumentData mixed(int depth,Owner o,bool after){
    auto primitive=decode_cel(direct_wire(depth,after));auto& l=primitive.layers[0];auto a=decode_vector_line_archive(l);
    auto& sc=a.subcurves[1].value;sc.vertex_a=2;sc.vertex_b=1;
    if(!after)a.lines[0].value.members[1].selector=0;
    else{
        a.lines[1].value.members[0].selector=0;
        a.models[0].value.flags=0x13;a.models[0].value.crosspoints={0,-1};
        a.models[1].value.flags=0x10023;a.models[1].value.crosspoints={-1,1};
        a.crosspoints[0].value.words={1,1,0,0,128,144,0,0,128,128,0,0,128,112};
        a.crosspoints[1].value.words={1,1,0x3f800000,0x3f800000,256,144,0,0,256,128,0,0,256,112};
    }
    l.specific=encode_vector_line_archive(a);return owner_fixture(std::move(primitive),o,true,after);
}
// The previous MC has two SCs and deliberately narrow saved caches. Incoming
//selector0 reconstructs its first CP, but previous selector1 updates its LAST
//SC cache. The literal result therefore reaches x274, rather than x210.
inline DocumentData mixed_cache(int depth,Owner o,bool after){
    auto primitive=mixed(depth,Owner::Vert2121,after);auto& l=primitive.layers[0];auto a=decode_vector_line_archive(l);
    a.vertices[1].value.subcurves={4,1};a.vertices.push_back({5,{192,128,{0,4}},{0xa6}});
    a.subcurves[0].value.vertex_b=5;a.subcurves[0].value.control_x=160;
    a.subcurves.push_back({4,{5,1,224,128,0,{}},{0xb5}});
    a.models[0].value.subcurves={0,4};
    if(!after)a.models[0].value.scalars={128,128,129,129,111,111,146,146};
    a.high_water[0]=5;a.high_water[2]=4;l.specific=encode_vector_line_archive(a);
    l.planes[0].specific=vert_lists({0,1,2,3,4,5},{0,1,2,3},after?std::vector<int>{1,2,3}:std::vector<int>{0});
    return owner_fixture(std::move(primitive),o,true,after);
}
// Forceall and app0x20 bypass do not reconstruct any topology or cache.
inline DocumentData color_only(DocumentData d){if(d.layers[0].family==0x21200000||d.layers[0].family==0x20800000){auto a=decode_vector_paint_archive(d.layers[0]);a.base.lines[0].value.color=gray_color;d.layers[0].specific=encode_vector_paint_archive(a);}else{auto a=decode_vector_line_archive(d.layers[0]);a.lines[0].value.color=gray_color;d.layers[0].specific=encode_vector_line_archive(a);}return d;}
constexpr VectorBounds direct_changed{239,111,530,146};
constexpr VectorBounds direct_context{111,111,658,146};
constexpr Rect direct_redraw{12,4,23,7};
}
