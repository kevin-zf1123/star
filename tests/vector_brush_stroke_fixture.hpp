#pragma once
// Independent native-derived client-release graph and AA2 pixel literals.
// Input: genuine client5, width_px4, pressure/sampling/fadeOFF, interval15.
// H5C91A0/5C73B0/5CA0A0/5CC690 trace; H5B9880 keep-peer closure weld;
// H5D5720/5C9570 Work materializer; H5D2160/5D17A0 fresh full source copy.
// No apply/edit/transfer/mask/render kernel creates these expected fields.
#include "retas/vector_brush_stroke.hpp"
#include <array>
#include <algorithm>
#include <vector>
#include <utility>
#include <span>
#include <stdexcept>
namespace brsh_oracle {
using namespace retas;
inline void refs(Writer& w,std::span<const int> ids){w.i32(int(ids.size()));for(int id:ids)w.i32(id);}
inline void refs(Writer& w,std::initializer_list<int> ids){refs(w,std::span<const int>(ids.begin(),ids.size()));}
using Pools=std::array<std::vector<std::pair<int,Bytes>>,6>;
inline Bytes pools(const Pools& p){Writer w;for(const auto& list:p){Writer s;for(const auto& [id,b]:list){s.i32(id);s.section(b);}w.section(s.data);}return w.data;}
inline DocumentData input(int depth=32,unsigned family=0x21200000,unsigned child=0x22100001,int x=0,int y=0){
    auto d=make_document(32,24,depth,144);auto& owner=d.layers[0];owner.family=family;owner.common.x=x;owner.common.y=y;owner.common.name={0x80,0x40};owner.common.suffix={0x91};owner.suffix={0x92};owner.plane_suffix={0x93};d.preview={0xca,0xfe};d.layer_suffix={0x94};d.trailing={0x95};
    Pools base,face;Writer bh,fh;for(int i=0;i<6;++i){bh.i32(-1);fh.i32(i==1?0:-1);}bh.u8(0xa0);fh.u8(0xa1);
    Writer loop;refs(loop,{});loop.i32(0);for(int n=0;n<4;++n)loop.i32(0);loop.u8(0xb0);Writer r;r.section(loop.data);refs(r,{});refs(r,{});r.u8(0xb1);face[1].push_back({0,r.data});
    Writer core;core.section(bh.data);core.section(fh.data);core.section(pools(base));core.section(pools(face));core.u8(0xb2);
    auto common=owner.common;common.width=common.height=common.depth=0;common.resolution=2304;common.x=common.y=0;Writer topology,specific,border,archive;refs(topology,{});refs(topology,{});topology.u8(0xb3);specific.section(topology.data);refs(specific,{0});specific.u8(0xb4);Writer bc;bc.i32(0);bc.i32(0);bc.i32(0);bc.f64(2304);bc.string(common.name);for(int n:common.flags)bc.i32(n);bc.u64(common.color);bc.i32(0);bc.i32(0);for(const auto& pos:common.position){bc.f64(pos.value);bc.i32(pos.unit);bc.f64(pos.reference);}bc.i32(100);bc.i32(1);bc.i32(1);bc.raw(common.suffix);border.section(bc.data);border.section(specific.data);border.u8(0xb5);archive.section(core.data);archive.section(border.data);archive.u8(0xb6);owner.specific=archive.data;
    Plane p;p.family=child;p.common=common;p.common.name={0x81};p.suffix={0xc0};Writer ps;for(int i=0;i<3;++i)refs(ps,{});ps.u8(0xc1);p.specific=ps.data;owner.planes={p};owner.current_plane=0;return d;
}
inline constexpr std::uint64_t red=0xffff00000000ffffull;
inline const std::array<VectorBrushStrokeSample,5> gesture{{{{0,4},.2},{{4,4},.4},{{5,4.125},.6},{{6,4},.8},{{7,4.125},.1}}};
inline BrushToolSettings settings(int pattern=0){BrushToolSettings s;s.width_px=4;s.pattern_raw=pattern;return s;}
inline constexpr std::array<std::array<int,2>,5> square_vertices{{{48,32},{125,37},{132,62},{125,87},{88,92}}};
inline constexpr std::array<std::array<int,2>,5> square_controls{{{118,32},{132,42},{132,82},{118,92},{58,92}}};
inline constexpr std::array<std::array<int,2>,7> circle_vertices{{{68,32},{122,40},{131,60},{121,83},{88,91},{58,84},{49,64}}};
inline constexpr std::array<std::array<int,2>,7> circle_controls{{{114,34},{130,46},{132,74},{110,92},{66,90},{50,78},{48,50}}};
inline constexpr std::array<int,4> box{48,32,133,93};
inline DocumentData expected(DocumentData original,int pattern=0,std::uint64_t color=red){
    if(pattern!=0&&pattern!=1)throw std::invalid_argument("Brush literal pattern");
    const auto v=pattern?std::span<const std::array<int,2>>(circle_vertices):std::span<const std::array<int,2>>(square_vertices);
    const auto c=pattern?std::span<const std::array<int,2>>(circle_controls):std::span<const std::array<int,2>>(square_controls);const int n=int(v.size());
    auto& l=original.layers.at(0);Reader old(l.specific);(void)old.section();auto old_border=old.section();auto old_common=old_border.section();const auto raw_common=old_common.take(old_common.remaining());const Bytes common(raw_common.begin(),raw_common.end());
    Pools base,face;
    for(int i=0;i<n;++i){Writer vertex;vertex.i32(v[i][0]);vertex.i32(v[i][1]);if(i==0)refs(vertex,{0,n-1});else refs(vertex,{i-1,i});base[0].emplace_back(i,vertex.data);
        Writer sub;sub.i32(i);sub.i32((i+1)%n);sub.i32(c[i][0]);sub.i32(c[i][1]);sub.i32(0);refs(sub,{});base[2].emplace_back(i,sub.data);}
    Writer model;std::vector<int> subs;for(int i=0;i<n;++i)subs.push_back(i);refs(model,subs);model.u32(2);model.i32(-1);model.i32(0);model.i32(0);model.i32(1);model.i32(2);for(int x:box)model.i32(x);for(int i=0;i<4;++i)model.i32(0);model.i32(-1);model.i32(-1);base[3].emplace_back(0,model.data);
    const auto loop=[&](bool empty,int region,int selector,bool tail){Writer w;if(empty)refs(w,{});else{w.i32(1);w.i32(0);w.i32(selector);}w.i32(region);if(empty)for(int i=0;i<4;++i)w.i32(0);else for(int x:box)w.i32(x);if(tail)w.u8(0xb0);return w.data;};
    face[0].emplace_back(0,loop(false,0,0,false));Writer outside;outside.section(loop(true,0,0,true));refs(outside,{0});refs(outside,{});outside.u8(0xb1);face[1].emplace_back(0,outside.data);
    Writer inside;inside.section(loop(false,2,1,false));refs(inside,{});refs(inside,{0});face[1].emplace_back(2,inside.data);Writer material;material.i32(2);material.u32(1);material.u64(color);face[2].emplace_back(0,material.data);
    Writer bh,fh;for(int x:{n-1,-1,n-1,0,-1,-1})bh.i32(x);bh.u8(0xa0);for(int x:{0,2,0,-1,-1,-1})fh.i32(x);fh.u8(0xa1);
    Writer core;core.section(bh.data);core.section(fh.data);core.section(pools(base));core.section(pools(face));core.u8(0xb2);
    Writer top,specific,border,archive;refs(top,subs);refs(top,{0});top.u8(0xb3);specific.section(top.data);refs(specific,{0,2});specific.u8(0xb4);border.section(common);border.section(specific.data);border.u8(0xb5);archive.section(core.data);archive.section(border.data);archive.u8(0xb6);l.specific=archive.data;
    Writer paint;refs(paint,{0});refs(paint,{});refs(paint,{});paint.u8(0xc1);l.planes.at(std::size_t(l.current_plane)).specific=paint.data;
    // Only allocating pool visitors publish optional runtime H. Untouched lanes
    // retain the input witness (nullopt for the handcrafted in-memory input).
    for(const auto [slot,h]:std::array<std::pair<int,int>,6>{{{0,n-1},{2,n-1},{3,0},{6,0},{7,2},{8,0}}})l.runtime_vector_high_water[slot]=h;
    return original;
}
//Fresh Doc+288 source has sparse kept-peer closure identity, distinct from
//the dense5D17A0 destination. Literal framing does not run normalization.
inline Layer expected_work(int pattern=0,std::uint64_t color=red,int x=0,int y=0){
    if(pattern!=0&&pattern!=1)throw std::invalid_argument("Brush Work literal pattern");
    const auto v=pattern?std::span<const std::array<int,2>>(circle_vertices):std::span<const std::array<int,2>>(square_vertices);
    const auto c=pattern?std::span<const std::array<int,2>>(circle_controls):std::span<const std::array<int,2>>(square_controls);const int n=int(v.size());Pools base,face;
    for(int id=1;id<=n;++id){Writer vertex;vertex.i32(v[id%n][0]);vertex.i32(v[id%n][1]);if(id==n)refs(vertex,{n-1,0});else refs(vertex,{id-1,id});base[0].emplace_back(id,vertex.data);}
    for(int id=0;id<n;++id){Writer sub;sub.i32(id?id:n);sub.i32(id+1);sub.i32(c[id][0]);sub.i32(c[id][1]);sub.i32(0);refs(sub,{});base[2].emplace_back(id,sub.data);}
    //Closure5B96D0→5A4AF0→59E460 unions the modified SC0 stroke.
    //5A53F0 inflates trunc(LC.H)+1 even at width0: Square SC0
    //{48,32,126,38}→{47,31,127,39}; Circle {68,32,123,41}
    //→{67,31,124,42}. Union with the preceding whole center box
    //produces these source caches.5BE180 installs Loop with rebuild0;
    //5D15F0 and59C5A0 preserve the cache until destination rebuild.
    const std::array<int,4> stroke{pattern?48:47,31,133,93};
    std::vector<int> ids;for(int id=0;id<n;++id)ids.push_back(id);Writer model;refs(model,ids);model.u32(2);model.i32(-1);model.i32(0);model.i32(0);model.i32(1);model.i32(2);for(int value:box)model.i32(value);for(int value:stroke)model.i32(value);model.i32(-1);model.i32(-1);base[3].emplace_back(0,model.data);
    const auto loop=[&](bool empty,int region,int selector){Writer w;if(empty)refs(w,{});else{w.i32(1);w.i32(0);w.i32(selector);}w.i32(region);if(empty)for(int k=0;k<4;++k)w.i32(0);else for(int value:box)w.i32(value);return w.data;};
    face[0].emplace_back(0,loop(false,0,0));Writer outside;outside.section(loop(true,0,0));refs(outside,{0});refs(outside,{});face[1].emplace_back(0,outside.data);Writer inside;inside.section(loop(false,2,1));refs(inside,{});refs(inside,{0});face[1].emplace_back(2,inside.data);Writer material;material.i32(2);material.u32(1);material.u64(color);face[2].emplace_back(0,material.data);
    Writer bh,fh;for(int value:{n,-1,n-1,0,-1,-1})bh.i32(value);for(int value:{0,2,0,-1,-1,-1})fh.i32(value);Writer core;core.section(bh.data);core.section(fh.data);core.section(pools(base));core.section(pools(face));
    Writer common;common.i32(0);common.i32(0);common.i32(0);common.f64(2304);common.string("");for(int value:{0,1,0,0,0})common.i32(value);common.u64(0);common.i32(0);common.i32(0);for(int k=0;k<2;++k){common.f64(0);common.i32(0);common.f64(144);}common.i32(100);common.i32(1);common.i32(-1);
    std::vector<int> vertices;for(int id=1;id<=n;++id)vertices.push_back(id);Writer top,specific,border,archive;refs(top,vertices);refs(top,{0});specific.section(top.data);refs(specific,{0,2});border.section(common.data);border.section(specific.data);archive.section(core.data);archive.section(border.data);
    Layer owner;owner.family=0x21200000;owner.common.width=32;owner.common.height=24;owner.common.depth=32;owner.common.resolution=144;owner.common.x=x;owner.common.y=y;owner.current_plane=0;owner.specific=archive.data;Plane paint,line;paint.family=0x22100001;paint.common.depth=0;paint.common.resolution=2304;Writer pw;refs(pw,{0});refs(pw,{});refs(pw,{});paint.specific=pw.data;line.family=0x21110001;line.common=paint.common;line.common.color=0xffff000000000000ull;Writer lw;refs(lw,{});line.specific=lw.data;owner.planes={paint,line};return owner;
}
// Literal independent Q8 AA2 subpixel fractions. Order: top-left/right,
// bottom-left/right. Source pigments and target32/64 precision are separate.
struct Coverage {int x,y,a,b,c,d;};
inline constexpr std::array<Coverage,19> square_coverage{{
    {3,2,256,256,205,256},
    {4,2,256,256,256,256},
    {5,2,256,256,256,256},
    {6,2,256,256,256,256},
    {7,2,256,0,256,256},
    {3,3,154,256,103,256},
    {4,3,256,256,256,256},
    {5,3,256,256,256,256},
    {6,3,256,256,256,256},
    {7,3,256,256,256,256},
    {3,4,52,256,0,256},
    {4,4,256,256,256,256},
    {5,4,256,256,256,256},
    {6,4,256,256,256,256},
    {7,4,256,256,256,256},
    {4,5,0,256,0,0},
    {5,5,256,256,0,0},
    {6,5,256,256,0,0},
    {7,5,256,0,0,0}
}};
inline constexpr std::array<Coverage,20> circle_coverage{{
    {3,2,0,0,0,256},
    {4,2,256,256,256,256},
    {5,2,256,256,256,256},
    {6,2,256,0,256,256},
    {7,2,0,0,256,0},
    {3,3,256,256,256,256},
    {4,3,256,256,256,256},
    {5,3,256,256,256,256},
    {6,3,256,256,256,256},
    {7,3,256,256,256,256},
    {3,4,256,256,256,256},
    {4,4,256,256,256,256},
    {5,4,256,256,256,256},
    {6,4,256,256,256,256},
    {7,4,256,256,256,256},
    {3,5,0,256,0,0},
    {4,5,256,256,0,0},
    {5,5,256,256,0,0},
    {6,5,256,256,0,0},
    {7,5,256,0,0,0}
}};
inline Pixel pixel(int x,int y,int depth=32,int pattern=0,std::uint64_t color=red){
    if((depth!=32&&depth!=64)||(pattern!=0&&pattern!=1))throw std::invalid_argument("Brush literal RGBA profile");
    const auto records=pattern?std::span<const Coverage>(circle_coverage):std::span<const Coverage>(square_coverage);const auto found=std::find_if(records.begin(),records.end(),[&](Coverage p){return p.x==x&&p.y==y;});if(found==records.end())return {};
    const unsigned unit=depth==32?256:65536,source_alpha=depth==32?unsigned(color>>56):unsigned(color>>48);unsigned sum{},weight{};
    for(int fraction:{found->a,found->b,found->c,found->d}){const auto k=std::min(unit,unsigned(fraction)*(unit/256)+1);const auto a=unsigned((std::uint64_t(source_alpha)*k)/unit);sum+=a;weight+=depth==32?a:a>>8;}if(!weight||!(sum>>2))return {};
    return depth==32?Pixel::rgba8(unsigned(color>>8)&255,unsigned(color>>24)&255,unsigned(color>>40)&255,sum>>2):Pixel{std::uint16_t(color),std::uint16_t(color>>16),std::uint16_t(color>>32),std::uint16_t(sum>>2)};
}
} //namespace brsh_oracle
