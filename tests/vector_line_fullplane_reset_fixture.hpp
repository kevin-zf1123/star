#pragma once
#include "retas/document.hpp"
#include "retas/vector_geometry.hpp"
#include <array>
#include <vector>
namespace fullplane_oracle {
using namespace retas;
namespace simple {
inline void ids(Writer& w,std::initializer_list<int> list){w.i32(int(list.size()));for(int id:list)w.i32(id);}
inline void pool_record(Writer& w,int id,const Writer& value){w.i32(id);w.section(value.data);}
inline Bytes owner_literal(bool empty,bool orphan,int selector){
    std::array<Writer,6> pools;
    if(!empty){
        for(int id=0;id<(orphan?4:3);++id){Writer v;v.i32(id==3?144:96-32*id);v.i32(64);if(id==0)ids(v,{1});else if(id==1)ids(v,{0,1});else if(id==2)ids(v,{0});else ids(v,{});v.u8(0xd0+id);pool_record(pools[0],id,v);}
        for(int id=0;id<4;++id){Writer scale;scale.u32(0x3f800000);scale.u32((id&1)?0x3f800000:0);scale.u8(0xe0+id);pool_record(pools[1],id,scale);}
        for(int id=0;id<2;++id){Writer s;s.i32(2-id);s.i32(1-id);s.i32(48+32*id);s.i32(64);s.i32(0);if(id==0)ids(s,{0,1});else ids(s,{2,3});s.u8(0xf0+id);pool_record(pools[2],id,s);}
        for(int id=0;id<(orphan?2:1);++id){Writer m;if(id==0)ids(m,{0,1});else ids(m,{});m.u32(id==0?0x31:3);m.i32(id==0?0:-1);for(int k=0;k<2;++k){m.i32(0);m.i32(-1);}for(int v:std::array<int,8>{32,64,97,65,15,47,114,82})m.i32(id==0?v:0);m.i32(id==0?1:-1);m.i32(id==0?0:-1);m.u8(0xa8+id);pool_record(pools[3],id,m);}
        for(int id=0;id<2;++id){Writer cp;const int x=id==0?96:32;for(unsigned v:std::array<unsigned,14>{0,0,0x7fc12345,0xffc12345,unsigned(x),64,0,0,0,0,0,0,unsigned(x),64})cp.u32(v);cp.u8(0xc8+id);pool_record(pools[4],id,cp);}
        Writer lc;lc.i32(1);lc.i32(0);lc.i32(selector);lc.u32(0x41800000);lc.u64(0xffffffff00000000ull);for(int v:{15,47,114,82})lc.i32(v);lc.u8(0xd8);pool_record(pools[5],0,lc);
    }
    // Exact literals derived from the native cursor branch and release order.
    // Neither this builder nor the expected document calls an editing kernel.
    const std::array<int,6> h=empty?std::array<int,6>{orphan?3:1,3,1,-1,-1,-1}:std::array<int,6>{orphan?3:2,3,1,orphan?1:0,1,0};
    Writer header,body,out;for(int n:h)header.i32(n);header.u8(0xb4);for(const auto& p:pools)body.section(p.data);body.u8(0xb5);out.section(header.data);out.section(body.data);out.u8(0xb6);return out.data;
}
inline Bytes plane_literal(bool empty,bool orphan){Writer topology,lines,out;if(empty){ids(topology,{});ids(topology,{});ids(lines,{});}else{if(orphan)ids(topology,{3,2,1,0});else ids(topology,{2,1,0});if(orphan)ids(topology,{1,0});else ids(topology,{0});ids(lines,{0});}topology.u8(0xa1);lines.u8(0xb2);out.section(topology.data);out.section(lines.data);out.u8(0xc3);return out.data;}
inline DocumentData document_literal(int depth,unsigned family,unsigned alias,int selector,bool empty,bool orphan){
    auto d=make_document(32,24,depth,144);d.preview={0xca,0xfe};d.base.suffix={0x92};d.layer_suffix={0x96};d.trailing={0x97};
    auto& l=d.layers[0];l.family=family;l.common.flags={0,1,1,1,0};l.common.name={0x81,0x40,0x0d,0xfe};l.common.suffix={0x91};l.suffix={0x95};l.plane_suffix={0x94};l.specific=owner_literal(empty,orphan,selector);
    Plane p;p.family=alias;p.common=l.common;p.common.width=p.common.height=p.common.depth=0;p.common.resolution=2304;p.common.color=0xffff000000000000ull;p.suffix={0x93};p.specific=plane_literal(empty,orphan);l.planes={p};l.current_plane=0;
    if(empty){const std::array<int,6> h{orphan?3:1,3,1,-1,-1,-1};for(unsigned i=0;i<6;++i)l.runtime_vector_high_water[i]=h[i];}
    return d;
}
}
namespace complex {
inline void ids(Writer& w,std::initializer_list<int> list){w.i32(int(list.size()));for(int id:list)w.i32(id);}
inline void record(Writer& w,int id,const Writer& value){w.i32(id);w.section(value.data);}
constexpr std::array<int,6> source_h{5,7,3,1,3,1};
constexpr std::array<int,6> fresh_result_h{-1,-1,3,-1,-1,1};
constexpr std::array<int,6> warm_h{8,10,6,4,7,5};
constexpr std::array<std::array<int,2>,6> points{{{192,80},{64,64},{96,64},{32,64},{128,64},{160,64}}};
constexpr std::array<std::array<int,8>,2> model_boxes{{{32,64,97,65,15,47,114,82},{96,64,161,65,79,47,178,82}}};
inline std::array<int,4> line_box(int model,int bbox_mode){
    if(bbox_mode==1)return {0,0,0,0};
    if(bbox_mode==2)return {120,90,20,10};
    if(bbox_mode==3)return {800,800,816,816};
    const auto& b=model_boxes[std::size_t(model)];return {b[4],b[5],b[6],b[7]};
}
inline Bytes owner_literal(bool empty,bool warm,int bbox_mode){
    std::array<Writer,6> pools;
    if(!empty){
        for(int id=0;id<6;++id){Writer v;v.i32(points[std::size_t(id)][0]);v.i32(points[std::size_t(id)][1]);
            switch(id){case 0:ids(v,{});break;case 1:ids(v,{2,3});break;case 2:ids(v,{3,0});break;case 3:ids(v,{2});break;case 4:ids(v,{0,1});break;case 5:ids(v,{1});break;}
            v.u8(0xd0+id);record(pools[0],id,v);
        }
        for(int id=0;id<8;++id){Writer scale;scale.u32(0x3f800000);scale.u32((id&1)?0:0x3f800000);scale.u8(0xe0+id);record(pools[1],id,scale);}
        constexpr std::array<std::array<int,5>,4> subfields{{{2,4,112,64,1},{4,5,144,64,1},{3,1,48,64,0},{1,2,80,64,0}}};
        for(int id=0;id<4;++id){Writer s;for(int field:subfields[std::size_t(id)])s.i32(field);switch(id){case 0:ids(s,{7,6});break;case 1:ids(s,{5,4});break;case 2:ids(s,{3,2});break;case 3:ids(s,{1,0});break;}s.u8(0xf0+id);record(pools[2],id,s);}
        for(int id=0;id<2;++id){Writer m;if(id==0)ids(m,{2,3});else ids(m,{0,1});m.u32(0x31);m.i32(id);for(int k=0;k<2;++k){m.i32(0);m.i32(-1);}for(int field:model_boxes[std::size_t(id)])m.i32(field);m.i32(id==0?1:3);m.i32(id==0?0:2);m.u8(0xa8+id);record(pools[3],id,m);}
        constexpr std::array<int,4> cp_x{96,32,160,96};
        for(int id=0;id<4;++id){Writer cp;const auto x=unsigned(cp_x[std::size_t(id)]);for(unsigned word:std::array<unsigned,14>{0,0,0x7fc12345,0xffc12345,x,64,0,0,0,0,0,0,x,64})cp.u32(word);cp.u8(0xc8+id);record(pools[4],id,cp);}
        for(int id=0;id<2;++id){Writer lc;lc.i32(1);lc.i32(id);lc.i32(id==0?1:0);lc.u32(0x41800000);lc.u64(id==0?0xffffffff00000000ull:0xffff0000ffffffffull);for(int field:line_box(id,bbox_mode))lc.i32(field);lc.u8(0xd8+id);record(pools[5],id,lc);}
    }
    // These complete result fields are hand-authored literals from the native
    // endpoint-first MC physical list, residual Vertex list, then LC list.
    // No editing/reset kernel is called to generate source or wanted bytes.
    const auto h=empty?(warm?warm_h:fresh_result_h):source_h;
    Writer header,body,out;for(int field:h)header.i32(field);header.u8(0xb4);for(const auto& p:pools)body.section(p.data);body.u8(0xb5);out.section(header.data);out.section(body.data);out.u8(0xb6);return out.data;
}
inline Bytes plane_literal(bool empty){Writer topology,lines,out;if(empty){ids(topology,{});ids(topology,{});ids(lines,{});}else{ids(topology,{0,3,1,2,4,5});ids(topology,{1,0});ids(lines,{0,1});}topology.u8(0xa1);lines.u8(0xb2);out.section(topology.data);out.section(lines.data);out.u8(0xc3);return out.data;}
inline DocumentData document_literal(int depth,unsigned family,unsigned alias,bool warm,bool empty,int bbox_mode){
    auto d=make_document(32,24,depth,144);d.preview={0xca,0xfe};d.base.suffix={0x92};d.layer_suffix={0x96};d.trailing={0x97};
    auto& l=d.layers[0];l.family=family;l.common.flags={0,1,1,1,0};l.common.name={0x81,0x40,0x0d,0xfe};l.common.suffix={0x91};l.suffix={0x95};l.plane_suffix={0x94};l.specific=owner_literal(empty,warm,bbox_mode);
    Plane p;p.family=alias;p.common=l.common;p.common.width=p.common.height=p.common.depth=0;p.common.resolution=2304;p.common.color=0xffff000000000000ull;p.suffix={0x93};p.specific=plane_literal(empty);l.planes={p};l.current_plane=0;
    if(warm||empty){const auto h=warm?warm_h:fresh_result_h;for(unsigned i=0;i<6;++i)l.runtime_vector_high_water[i]=h[i];}
    return d;
}
}
}
