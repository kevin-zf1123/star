#pragma once
#include "vector_menu_pure_line_fixture.hpp"
#include <algorithm>
#include <map>

namespace combined_clear_marked_fixture {
using namespace retas;
using namespace pure_clear_research_v2;
struct Settings {unsigned marks{};bool reverse{},warm{},crosspoints{};int depth{64};unsigned alias{0x21110001};};
struct Group {int id;std::vector<int> models;};
inline std::vector<Group> groups(Settings s){
    std::vector<Group> out;bool retained=false;
    if(!s.marks)return out;
    for(int j=0;j<4;++j){const int id=s.reverse?7-j:4+j;const bool keep=!(s.marks&(1u<<(id-4)));
        if(keep&&!retained)out.push_back({int(out.size()+1),{}});
        if(keep)out.back().models.push_back(id);retained=keep;
    }return out;
}
inline std::vector<std::pair<int,bool>> endpoints(Settings s){
    std::vector<std::pair<int,bool>> out;if(!s.marks)return out;
    bool previous=false;
    for(int j=0;j<4;++j){const int id=s.reverse?7-j:4+j;const bool marked=(s.marks&(1u<<(id-4)))!=0;
        if(j&&marked!=previous)out.emplace_back(id,!marked);previous=marked;
    }return out;
}
inline Bytes cp_record(int model,bool head,bool sampled){
    const unsigned x=64u+32u*unsigned(model-4)+(head?0u:32u);
    Writer cp;for(unsigned n:{sampled?1u:3u,sampled?1u:3u,sampled&&!head?0x3f800000u:0u,sampled&&!head?0x3f800000u:0u,
        x,head?104u:88u,0u,0u,x,96u,0u,0u,x,head?88u:104u})cp.u32(n);
    return cp.data;
}
inline VectorBounds model_box(int id){return {55+32*(id-4),87,106+32*(id-4),106};}
inline VectorBounds group_box(const Group& g){int lo=8,hi=3;for(int id:g.models){lo=std::min(lo,id);hi=std::max(hi,id);}return {model_box(lo).left,87,model_box(hi).right,106};}
inline std::vector<int> owner_order(Settings s){
    const auto all=groups(s);std::vector<int> out;if(!s.marks)return {0};if(all.empty())return out;
    const int first=s.reverse?7:4;const bool first_keep=!(s.marks&(1u<<(first-4)));
    for(const auto& g:all)if(!first_keep||g.id!=1)out.push_back(g.id);
    if(first_keep)out.push_back(1);return out;
}
inline std::array<int,12> high_water(Settings s,bool after){
    auto h=source_h;h[0]=8;h[2]=h[3]=7;h[4]=s.crosspoints?7:-1;
    if(after&&s.marks){h[5]=groups(s).empty()?-1:int(groups(s).size());if(!s.crosspoints&&!endpoints(s).empty())h[4]=int(endpoints(s).size()-1);}
    if(s.warm&&after&&s.marks)h[5]=8;
    if(s.warm&&after&&!s.crosspoints&&!endpoints(s).empty())h[4]=8;
    return h;
}
inline Bytes fixture(Settings s,bool after,bool face_mark=true,bool select_paint=true){
    const bool deleted_face=after&&face_mark&&select_paint;
    Pools base,face;const auto retained=groups(s);const auto transitions=endpoints(s);
    std::map<std::pair<int,bool>,int> corner_ids;
    if(s.crosspoints)for(int id=4;id<8;++id)for(bool head:{true,false})corner_ids[{id,head}]=2*(id-4)+(head?0:1);
    if(after)for(auto key:transitions)if(!corner_ids.contains(key))corner_ids[key]=int(corner_ids.size());
    const auto ref_vector=[](Writer& w,const std::vector<int>& ids){w.i32(int(ids.size()));for(int id:ids)w.i32(id);};
    constexpr std::array<std::array<int,2>,4> square{{{32,32},{224,32},{224,224},{32,224}}};
    for(int id=0;id<9;++id){const int x=id<4?square[id][0]:64+32*(id-4),y=id<4?square[id][1]:96;
        Writer v;v.i32(x);v.i32(y);if(id<4){if(id==0)refs(v,{0,3});if(id==1)refs(v,{1,0});if(id==2)refs(v,{2,1});if(id==3)refs(v,{3,2});}
        else if(id==4)refs(v,{4});else if(id==8)refs(v,{7});else{v.i32(2);v.i32(id-1);v.i32(id);}v.u8(0xa1);base[0].push_back({id,v.data});}
    for(int id=0;id<8;++id){const int first=id,second=id<4?(id+1)%4:id+1;const int x1=id<4?square[first][0]:64+32*(id-4),y1=id<4?square[first][1]:96;
        const int x2=id<4?square[second][0]:x1+32,y2=id<4?square[second][1]:96;
        Writer sc;sc.i32(first);sc.i32(second);sc.i32((x1+x2)/2);sc.i32((y1+y2)/2);sc.i32(id);refs(sc,{});sc.u8(0xa2);base[2].push_back({id,sc.data});
        Writer m;refs(m,{id});unsigned flags=0x43u;if(id>=4&&(s.marks&(1u<<(id-4))))flags|=0x10000u;
        if(id>=4&&corner_ids.contains({id,true}))flags|=0x10u;if(id>=4&&corner_ids.contains({id,false}))flags|=0x20u;m.u32(flags);
        int line=id<4?-1:0;if(after&&s.marks&&id>=4){line=-1;for(const auto& g:retained)if(std::ranges::find(g.models,id)!=g.models.end())line=g.id;}m.i32(line);
        if(id<4){m.i32(0);m.i32(0);m.i32(1);m.i32(0);}else{m.i32(0);m.i32(1);m.i32(0);m.i32(1);}
        for(int n:{std::min(x1,x2),std::min(y1,y2),std::max(x1,x2)+1,std::max(y1,y2)+1})m.i32(n);
        const auto box=id<4?VectorBounds{}:model_box(id);for(int n:{box.left,box.top,box.right,box.bottom})m.i32(n);
        for(bool head:{true,false})m.i32(corner_ids.contains({id,head})?corner_ids.at({id,head}):-1);m.u8(0xa3);base[3].push_back({id,m.data});
    }
    std::vector<std::pair<int,Bytes>> corners;
    for(auto [key,id]:corner_ids){const bool rewritten=after&&std::ranges::find(transitions,key)!=transitions.end();corners.push_back({id,cp_record(key.first,key.second,rewritten)});}
    std::ranges::sort(corners,{},&std::pair<int,Bytes>::first);base[4]=std::move(corners);
    const auto line=[&](int id,const std::vector<int>& members,VectorBounds b,bool original){Writer l;l.i32(int(members.size()));for(int mc:members){l.i32(mc);l.i32(s.reverse?0:1);}l.u32(0x41000000);l.u64(0xffffffff00000000ull);for(int n:{b.left,b.top,b.right,b.bottom})l.i32(n);if(original)l.u8(0xe8);base[5].push_back({id,l.data});};
    if(!after||!s.marks){std::vector<int> members=s.reverse?std::vector<int>{7,6,5,4}:std::vector<int>{4,5,6,7};line(0,members,{55,87,202,106},true);}
    else for(const auto& g:retained)line(g.id,g.models,group_box(g),false);
    face[0].push_back({0,loop({{3,0},{2,0},{1,0},{0,0}},1,{32,32,225,225})});face[0].push_back({1,loop({{4,1},{5,1},{6,1},{7,1},{7,0},{6,0},{5,0},{4,0}},0,{64,96,193,97})});
    Writer r0;r0.section(loop({{0,1},{1,1},{2,1},{3,1}},0,{32,32,225,225}));refs(r0,{1});if(deleted_face)refs(r0,{});else refs(r0,{0});r0.u8(0xa5);face[1].push_back({0,r0.data});
    Writer r1;r1.section(loop({},1,{}));refs(r1,{0});refs(r1,{});r1.u8(0xea);face[1].push_back({1,r1.data});Writer f;f.i32(0);f.u32(face_mark?0x10001u:1u);f.u64(0xffff00000000ffffull);f.u8(0xa6);if(!deleted_face)face[2].push_back({0,f.data});
    auto h=high_water(s,after);h[8]=deleted_face?-1:0;h[9]=h[10]=h[11]=-1;Writer bh,fh;for(int i=0;i<6;++i)bh.i32(h[i]);bh.u8(0xa7);for(int i=6;i<12;++i)fh.i32(h[i]);fh.u8(0xa8);
    Writer core;core.section(bh.data);core.section(fh.data);core.section(pools(base));core.section(pools(face));core.u8(0xa9);
    Writer top,bs,border;refs(top,{0,1,2,3,4,5,6,7,8});refs(top,{0,1,2,3,4,5,6,7});top.u8(0xba);bs.section(top.data);refs(bs,{0,1});bs.u8(0xbb);border.section(common(0,0,0,2304,false,false));border.section(bs.data);border.u8(0xbc);
    Writer owner;owner.section(core.data);owner.section(border.data);owner.u8(0xbd);Writer paint,pure_list;if(deleted_face)refs(paint,{});else refs(paint,{0});refs(paint,{});refs(paint,{});paint.u8(0xbe);ref_vector(pure_list,after?owner_order(s):std::vector<int>{0});pure_list.u8(0xc7);
    Writer planes;planes.i32(2);planes.i32(0);for(int i=0;i<2;++i){Writer p;p.section(common(0,0,0,2304,true,i==0||select_paint,true,i+1));p.section(i?paint.data:pure_list.data);p.u8(0x93);planes.u32(i?0x22100001:s.alias);planes.section(p.data);}planes.u8(0x94);
    Writer b;const auto length=[&](double value){b.f64(value);b.i32(0);b.f64(144);};length(16);length(16);b.i32(0);for(int i=2;i<14;++i)length(i);b.f64(100);length(16);length(16);b.f64(144);b.f64(144);b.i32(0);b.u8(0x92);
    Writer layer;layer.section(common(16,16,s.depth,144,true,true,true));layer.section(owner.data);layer.section(planes.data);layer.u8(0x95);Writer layers;layers.i32(1);layers.i32(0);layers.u32(0x21200000);layers.section(layer.data);layers.u8(0x96);
    Writer out;out.raw(ascii("CCEL"));out.u16(0x100);out.section(Bytes{0xca,0xfe});out.section(b.data);out.section(layers.data);out.u8(0x97);return out.data;
}
}
