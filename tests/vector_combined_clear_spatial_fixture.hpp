#pragma once
#include "vector_menu_pure_line_fixture.hpp"
namespace combined_clear_spatial_fixture {
using namespace retas;
using namespace pure_clear_research_v2;
// Native208 rectangle copied into an empty Paint212 Border, then unpainted
//edges dissolve in the single final5C1E10. Independently framed expected H:
//copy allocates V/SC/MC0..3, Loop0, Regions1/2; merge-exterior frees1 first;
//final materializer frees2 then geometry in physical0..3 order. Hole cursors
//keep V/SC/MC H3 and Region H2 even with all those new records retired.
inline Bytes empty(int depth,unsigned alias,bool converted=false,int vertex_high=3){
    Pools base,face;Writer r;r.section(loop({},0,{}));refs(r,{});refs(r,{});r.u8(0xea);face[1].push_back({0,r.data});
    const std::array<int,12> h=converted?std::array<int,12>{vertex_high,-1,vertex_high,vertex_high,-1,-1,-1,2,-1,-1,-1,-1}:std::array<int,12>{-1,-1,-1,-1,-1,-1,-1,0,-1,-1,-1,-1};
    Writer bh,fh;for(int i=0;i<6;++i)bh.i32(h[i]);bh.u8(0xa7);for(int i=6;i<12;++i)fh.i32(h[i]);fh.u8(0xa8);
    Writer core;core.section(bh.data);core.section(fh.data);core.section(pools(base));core.section(pools(face));core.u8(0xa9);
    Writer top,bs,border;refs(top,{});refs(top,{});top.u8(0xba);bs.section(top.data);refs(bs,{0});bs.u8(0xbb);border.section(common(0,0,0,2304,false,false));border.section(bs.data);border.u8(0xbc);
    Writer owner;owner.section(core.data);owner.section(border.data);owner.u8(0xbd);
    Writer pure,paint;refs(pure,{});pure.u8(0xc7);for(int i=0;i<3;++i)refs(paint,{});paint.u8(0xbe);
    Writer planes;planes.i32(2);planes.i32(0);for(int i=0;i<2;++i){Writer p;p.section(common(0,0,0,2304,true,true,false,i+1));p.section(i?paint.data:pure.data);p.u8(0x93);planes.u32(i?0x22100001:alias);planes.section(p.data);}planes.u8(0x94);
    Writer b;const auto length=[&](double v){b.f64(v);b.i32(0);b.f64(144);};length(16);length(16);b.i32(0);for(int i=2;i<14;++i)length(i);b.f64(100);length(16);length(16);b.f64(144);b.f64(144);b.i32(0);b.u8(0x92);
    Writer layer;layer.section(common(16,16,depth,144,true,true,true));layer.section(owner.data);layer.section(planes.data);layer.u8(0x95);Writer layers;layers.i32(1);layers.i32(0);layers.u32(0x21200000);layers.section(layer.data);layers.u8(0x96);
    Writer out;out.raw(ascii("CCEL"));out.u16(0x100);out.section(Bytes{0xca,0xfe});out.section(b.data);out.section(layers.data);out.u8(0x97);return out.data;
}
}
