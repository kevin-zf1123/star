#pragma once
#include "vector_menu_pure_line_fixture.hpp"
namespace combined_clear_middle_fixture {
using namespace retas;using namespace pure_clear_research_v2;
// Independent planar arrangement: actual rectangle(96,80)-(128,112)
//crosses the rod at EXISTING V5/V6. Copy allocates rectangle V9..12,
//MC/SC8..11; right/left splits create12/13 then reuse9/create14.
//The rod divides the selected rectangle into two positive Regions4/5.
//With Paint unselected, equal red Faces merge back into original Region0;
//the selected MC5 and copied rectangle dissolve, while the two retained
//rod runs survive. Converter5B6E90 creates CP0/1 at V6 and rebuilds MC6
//cache before spatial detach; MC4 remains zero. The later5B7760 keeps
//those MC caches and inactive CP control words. Sorted fan allocates MC6 CP0, then MC5 CP1;
//end4 gets CP2 before final materializer frees CP1. Right run turns at V7.
inline Bytes fixture(int depth,unsigned alias,bool after){
    Pools base,face;constexpr std::array<std::array<int,2>,9> xy{{{32,32},{224,32},{224,224},{32,224},{64,96},{96,96},{128,96},{160,128},{192,96}}};
    for(int id=0;id<9;++id){Writer v;v.i32(xy[id][0]);v.i32(xy[id][1]);if(id==0)refs(v,{0,3});else if(id==1)refs(v,{1,0});else if(id==2)refs(v,{2,1});else if(id==3)refs(v,{3,2});else if(id==4)refs(v,{4});else if(id==5){if(after)refs(v,{4});else refs(v,{4,5});}else if(id==6){if(after)refs(v,{6});else refs(v,{5,6});}else if(id==7)refs(v,{6,7});else refs(v,{7});v.u8(0xa1);base[0].push_back({id,v.data});}
    for(int id=0;id<8;++id){if(after&&id==5)continue;const int va=id,vb=id<4?(id+1)%4:id+1;Writer sc;sc.i32(va);sc.i32(vb);sc.i32((xy[va][0]+xy[vb][0])/2);sc.i32((xy[va][1]+xy[vb][1])/2);sc.i32(id);refs(sc,{});sc.u8(0xa2);base[2].push_back({id,sc.data});
        Writer mc;refs(mc,{id});mc.u32(after&&id==4?0x63:after&&id==6?0x53:0x43);mc.i32(id<4?-1:after&&id>=6?1:0);
        if(id<4){for(int n:{0,0,1,0})mc.i32(n);}else{const int hole=after&&id==4?2:1;for(int n:{0,hole,0,hole})mc.i32(n);}
        if(after&&id==6){for(int n:{128,96,161,129,119,87,170,138})mc.i32(n);}else if(id==4||id==6){for(int i=0;i<8;++i)mc.i32(0);}else{
            for(int n:{std::min(xy[va][0],xy[vb][0]),std::min(xy[va][1],xy[vb][1]),std::max(xy[va][0],xy[vb][0])+1,std::max(xy[va][1],xy[vb][1])+1})mc.i32(n);
            if(id<4)for(int i=0;i<4;++i)mc.i32(0);else for(int n:{std::min(xy[va][0],xy[vb][0])-9,std::min(xy[va][1],xy[vb][1])-9,std::max(xy[va][0],xy[vb][0])+10,std::max(xy[va][1],xy[vb][1])+10})mc.i32(n);
        }
        mc.i32(after&&id==6?0:-1);mc.i32(after&&id==4?2:-1);mc.u8(0xa3);base[3].push_back({id,mc.data});
    }
    if(after){Writer start,end;for(unsigned n:{1u,3u,0x3e3504f3u,0u,128u,107u,0u,0u,128u,96u,132u,89u,127u,84u})start.u32(n);for(unsigned n:{1u,1u,0x3f800000u,0x3f800000u,96u,88u,0u,0u,96u,96u,0u,0u,96u,104u})end.u32(n);base[4].push_back({0,start.data});base[4].push_back({2,end.data});}
    const auto line=[&](int id,std::initializer_list<std::array<int,2>> members,VectorBounds box,bool original){Writer l;l.i32(int(members.size()));for(auto entry:members){l.i32(entry[0]);l.i32(entry[1]);}l.u32(0x41000000);l.u64(0xffffffff00000000ull);for(int n:{box.left,box.top,box.right,box.bottom})l.i32(n);if(original)l.u8(0xe8);base[5].push_back({id,l.data});};
    if(after){line(0,{{4,1}},{},true);line(1,{{6,1},{7,1}},{119,87,202,138},false);}else line(0,{{4,1},{5,1},{6,1},{7,1}},{55,87,202,138},true);
    face[0].push_back({0,loop({{3,0},{2,0},{1,0},{0,0}},1,{32,32,225,225})});
    if(after){auto right=loop({{6,1},{7,1},{7,0},{6,0}},0,{128,96,193,129});right.pop_back();face[0].push_back({1,right});auto left=loop({{4,0},{4,1}},0,{});left.pop_back();face[0].push_back({2,left});}
    else face[0].push_back({1,loop({{4,1},{5,1},{6,1},{7,1},{7,0},{6,0},{5,0},{4,0}},0,{64,96,193,129})});
    Writer r0;r0.section(loop({{0,1},{1,1},{2,1},{3,1}},0,{32,32,225,225}));if(after)refs(r0,{1,2});else refs(r0,{1});refs(r0,{0});r0.u8(0xa5);face[1].push_back({0,r0.data});Writer r1;r1.section(loop({},1,{}));refs(r1,{0});refs(r1,{});r1.u8(0xea);face[1].push_back({1,r1.data});Writer f;f.i32(0);f.u32(1);f.u64(0xffff00000000ffffull);f.u8(0xa6);face[2].push_back({0,f.data});
    const std::array<int,12> h=after?std::array<int,12>{12,-1,14,14,2,1,2,5,2,-1,-1,-1}:std::array<int,12>{8,-1,7,7,-1,0,1,1,0,-1,-1,-1};Writer bh,fh;for(int i=0;i<6;++i)bh.i32(h[i]);bh.u8(0xa7);for(int i=6;i<12;++i)fh.i32(h[i]);fh.u8(0xa8);Writer core;core.section(bh.data);core.section(fh.data);core.section(pools(base));core.section(pools(face));core.u8(0xa9);
    Writer top,bs,border;refs(top,{0,1,2,3,4,5,6,7,8});if(after)refs(top,{0,1,2,3,4,6,7});else refs(top,{0,1,2,3,4,5,6,7});top.u8(0xba);bs.section(top.data);refs(bs,{0,1});bs.u8(0xbb);border.section(common(0,0,0,2304,false,false));border.section(bs.data);border.u8(0xbc);Writer owner;owner.section(core.data);owner.section(border.data);owner.u8(0xbd);
    Writer pure,paint;if(after)refs(pure,{1,0});else refs(pure,{0});pure.u8(0xc7);refs(paint,{0});refs(paint,{});refs(paint,{});paint.u8(0xbe);Writer planes;planes.i32(2);planes.i32(0);for(int i=0;i<2;++i){Writer p;p.section(common(0,0,0,2304,true,i==0,false,i+1));p.section(i?paint.data:pure.data);p.u8(0x93);planes.u32(i?0x22100001:alias);planes.section(p.data);}planes.u8(0x94);
    Writer b;const auto length=[&](double v){b.f64(v);b.i32(0);b.f64(144);};length(16);length(16);b.i32(0);for(int i=2;i<14;++i)length(i);b.f64(100);length(16);length(16);b.f64(144);b.f64(144);b.i32(0);b.u8(0x92);Writer layer;layer.section(common(16,16,depth,144,true,true,true));layer.section(owner.data);layer.section(planes.data);layer.u8(0x95);Writer layers;layers.i32(1);layers.i32(0);layers.u32(0x21200000);layers.section(layer.data);layers.u8(0x96);Writer out;out.raw(ascii("CCEL"));out.u16(0x100);out.section(Bytes{0xca,0xfe});out.section(b.data);out.section(layers.data);out.u8(0x97);return out.data;
}
inline Bytes source(int depth,unsigned alias=0x21110001){return fixture(depth,alias,false);}
inline Bytes want(int depth,unsigned alias=0x21110001){return fixture(depth,alias,true);}
// Paint-selected companion: rectangle (96,80)-(128,112) is cut by the
// existing rod V5--V6. Converter allocates V9..12 and MC8..11; splitting
// right9 creates12/13 then releases9, splitting left11 reuses9/creates14.
// R4(bottom) and R5(top) lose their Faces and merge into the free R2.
// Loop3 is the reversed rectangle with both retained rod trees attached.
// These coordinates, physical orders and allocator events are independent
// literals; no Clear, converter, history or geometry editor constructs them.
inline DocumentData joint_want(int depth,unsigned alias){
    auto d=decode_cel(want(depth,alias));auto& owner=d.layers[0];auto a=decode_vector_paint_archive(owner);
    for(auto& v:a.base.vertices){if(v.index==5)v.value.subcurves={4,9,14};if(v.index==6)v.value.subcurves={6,12,13};}
    a.base.vertices.push_back({9,{96,80,{8,14}},{}});a.base.vertices.push_back({10,{128,80,{8,12}},{}});
    a.base.vertices.push_back({11,{128,112,{10,13}},{}});a.base.vertices.push_back({12,{96,112,{10,9}},{}});
    constexpr std::array<std::array<int,9>,6> edges{{
        {8,9,10,112,80,96,80,129,81}, {9,12,5,96,104,96,96,97,113},
        {10,11,12,112,112,96,112,129,113}, {12,10,6,128,88,128,80,129,97},
        {13,6,11,128,104,128,96,129,113}, {14,5,9,96,88,96,80,97,97}}};
    for(auto e:edges){a.base.subcurves.push_back({e[0],{e[1],e[2],e[3],e[4],e[0],{}},{}});
        VectorModelCurve m;m.subcurves={e[0]};m.flags=3;m.line=-1;m.target_kinds={0,1};m.targets={3,2};m.crosspoints={-1,-1};m.scalars={e[5],e[6],e[7],e[8],0,0,0,0};a.base.models.push_back({e[0],m,{}});}
    for(auto& m:a.base.models)if(m.index==4||m.index==6||m.index==7)m.value.targets={3,3};
    a.loops.resize(1);a.loops.push_back({3,{{{9,0},{10,0},{13,0},{6,1},{7,1},{7,0},{6,0},{12,0},{8,0},{14,0},{4,0},{4,1}},0,{96,80,193,129},{}},{}});
    a.regions[0].value.holes={3};
    a.regions.push_back({2,{{{{13,1},{10,1},{9,1},{14,1},{8,1},{12,1}},2,{96,80,129,113},{}},{},{}},{}});
    a.border.vertices={0,1,2,3,4,5,6,7,8,9,10,11,12};a.border.models={0,1,2,3,4,6,7,8,10,12,13,9,14};a.border.regions={0,1,2};
    a.base.high_water={12,-1,14,14,2,1};a.face_high_water={3,5,2,-1,-1,-1};
    for(auto [slot,high]:std::array<std::pair<unsigned,int>,8>{{{0,12},{2,14},{3,14},{4,2},{5,1},{6,3},{7,5},{8,2}}})owner.runtime_vector_high_water[slot]=high;
    owner.planes[1].common.flags[2]=1;owner.specific=encode_vector_paint_archive(a);return d;
}

}
