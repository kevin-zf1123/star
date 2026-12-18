#pragma once
// Hand-framed Pure FullPlane source/want CELs. No editor or geometry encoder
// constructs expected graphs. Static-source oracles are not native goldens.
#include "retas/document.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/fill.hpp"
#include <array>
#include <initializer_list>

namespace pure_fullplane_fixture {
constexpr std::size_t active_pure_plane=0;
constexpr std::size_t visible_paint_plane=1;
using namespace retas;
using Pools=std::array<std::vector<std::pair<int,Bytes>>,6>;
constexpr std::array<int,12> source_h{6,-1,5,5,-1,0,1,1,2,1,0,0};
enum class Case { FullSoft, FullEmptyMarker, FullNoSelected, FullPendingOnly, EmptyLC, FullCombined };
constexpr std::array cases{Case::FullSoft,Case::FullEmptyMarker,Case::FullNoSelected,Case::FullPendingOnly,Case::EmptyLC,Case::FullCombined};
inline bool line_absent_source(Case c){return c==Case::FullEmptyMarker||c==Case::FullPendingOnly;}
inline bool releases_lc(Case c){return c==Case::FullSoft||c==Case::FullCombined;}
inline std::array<int,12> wire_h(Case c,bool after,bool multiple=false,bool sparse=false,int warm=-2){auto h=source_h;
    h[5]=line_absent_source(c)?-1:multiple?(sparse?83:1):(sparse?47:0);
    if(after&&releases_lc(c))h[5]=warm>=-1?warm:multiple?(sparse?83:1):(sparse?47:-1);
    if(after&&(c==Case::FullPendingOnly||c==Case::FullCombined))h[6]=0;return h;}
inline std::array<std::optional<int>,12> want_runtime_h(Case c,bool multiple=false,bool sparse=false,int warm=-2){std::array<std::optional<int>,12> h{};
    if(warm>=-1)h[5]=warm;
    if(releases_lc(c))h[5]=warm>=-1?warm:multiple?(sparse?83:1):(sparse?47:-1);
    if(c==Case::FullPendingOnly||c==Case::FullCombined){h[0]=6;h[2]=5;h[3]=5;h[6]=0;}return h;}
constexpr VectorBounds lc_saved{55,87,202,106};

inline void refs(Writer& w,std::initializer_list<int> ids){w.i32(int(ids.size()));for(int id:ids)w.i32(id);}
inline Bytes pools(const Pools& p){Writer out;for(const auto& rows:p){Writer s;for(const auto& [id,b]:rows){s.i32(id);s.section(b);}out.section(s.data);}return out.data;}
inline Bytes common(int w,int h,int depth,double dpi,bool visible=true,bool marked=true,bool scope=false,int ordinal=1){
    Writer out;out.i32(w);out.i32(h);out.i32(depth);out.f64(dpi);out.string("Pure Clear positional literal");
    for(int v:{0,visible?1:0,marked?1:0,scope?1:0,0})out.i32(v);
    out.u64(0xffff000000ff0000ull);out.i32(0);out.i32(0);
    for(int i=0;i<2;++i){out.f64(0);out.i32(-1);out.f64(0);}out.i32(100);out.i32(1);out.i32(ordinal);out.u8(0x91);return out.data;
}
inline Bytes loop(std::initializer_list<std::array<int,2>> members,int region,VectorBounds b){
    Writer w;w.i32(int(members.size()));for(auto m:members){w.i32(m[0]);w.i32(m[1]);}w.i32(region);for(int n:{b.left,b.top,b.right,b.bottom})w.i32(n);w.u8(0xa4);return w.data;
}
inline Bytes texture(){
    // Canonical dense1x1 depth32 image, full256x256 physical tile. Hidden
    // texture still participates in source/output material ownership admission.
    Writer header,extent,blocks,image,framed,leaf;header.u16(0x100);header.u32(1);header.u32(1);header.u32(32);header.f64(72);header.u32(1);header.u8(3);header.u8(0xf1);
    for(int n:{0,0,1,1})extent.i32(n);extent.u8(0);extent.u8(0xf2);Bytes pixels(256*256*4,0);pixels[0]=255;pixels[3]=255;pixels[10000]=0xab;
    blocks.u8(1);blocks.u32(std::uint32_t(pixels.size()));blocks.raw(pixels);blocks.u8(0xf3);image.section(header.data);image.section(extent.data);image.section(blocks.data);image.u8(0xf4);framed.section(image.data);leaf.raw(framed.data);
    leaf.string(Bytes{0x81,0x40,0,0x0d,0xfe});leaf.u32(0x55aa0001);refs(leaf,{2});leaf.i32(32);leaf.i32(32);leaf.u32(0x41800000);leaf.u32(0x41800000);leaf.u32(0);leaf.u32(0);leaf.u8(0xf5);return leaf.data;
}
inline Bytes fixture(int depth,unsigned alias,Case kind,bool after,bool multiple=false,bool sparse=false,int warm=-2,int marked_face=0,bool repeated_side=false,bool retained_width=false,bool repeated_member=false,bool select208=false){
    Pools base,face;
    const bool selected=kind!=Case::FullNoSelected&&kind!=Case::FullPendingOnly;
    const bool dissolved=!select208&&after&&(kind==Case::FullPendingOnly||kind==Case::FullCombined);
    const int first_line=sparse?47:0,second_line=sparse?83:1;
    const bool has_line=!line_absent_source(kind)&&!(after&&(select208?selected:releases_lc(kind)));
    constexpr std::array<std::array<int,2>,7> xy{{{32,32},{224,32},{224,224},{32,224},{64,96},{128,96},{192,96}}};
    constexpr std::array<std::array<int,2>,6> ends{{{0,1},{1,2},{2,3},{3,0},{4,5},{5,6}}};
    constexpr std::array<std::array<int,4>,6> boxes{{{32,32,225,33},{224,32,225,225},{32,224,225,225},{32,32,33,225},{64,96,129,97},{128,96,193,97}}};
    constexpr std::array<std::array<int,4>,2> line_boxes{{{55,87,138,106},{119,87,202,106}}};
    for(int id=0;id<(dissolved?4:7);++id){Writer v;v.i32(xy[id][0]);v.i32(xy[id][1]);switch(id){case 0:refs(v,{0,3});break;case 1:refs(v,{1,0});break;case 2:refs(v,{2,1});break;case 3:refs(v,{3,2});break;case 4:refs(v,{4});break;case 5:refs(v,{4,5});break;case 6:refs(v,{5});break;}v.u8(0xa1);base[0].push_back({id,v.data});}
    for(int id=0;id<(dissolved?4:6);++id){const auto e=ends[id];Writer s;s.i32(e[0]);s.i32(e[1]);s.i32((xy[e[0]][0]+xy[e[1]][0])/2);s.i32((xy[e[0]][1]+xy[e[1]][1])/2);s.i32(id);if(retained_width&&id>=4)refs(s,{2*(id-4),2*(id-4)+1});else refs(s,{});s.u8(0xa2);base[2].push_back({id,s.data});
        Writer m;refs(m,{id});unsigned flags=0x43;
        if((kind==Case::FullPendingOnly||kind==Case::FullCombined)&&id>=4)flags=3;
        if(retained_width&&id>=4)flags=(flags&~2u)|(id==4?0x10u:0x20u);
        if(!select208&&id>=4&&(after&&releases_lc(kind)))flags|=0x10000;

        m.u32(flags);
        m.i32(id>=4?(has_line&&kind!=Case::EmptyLC?(multiple&&id==5?second_line:first_line):-1):-1);
        if(id<4){m.i32(0);m.i32(0);m.i32(1);m.i32(0);}else{m.i32(0);m.i32(1);m.i32(0);m.i32(1);}
        for(int n:boxes[id])m.i32(n);for(int n:id<4?std::array<int,4>{0,0,0,0}:line_boxes[id-4])m.i32(n);m.i32(retained_width&&id==4?0:-1);m.i32(retained_width&&id==5?1:-1);m.u8(0xa3);base[3].push_back({id,m.data});
    }
    if(retained_width){for(int id=0;id<4;++id){Writer n;n.u32(id%2?0x40000000:0x3f800000);n.u32(id%2?0x3f800000:0);n.u8(std::uint8_t(0xd1+id));base[1].push_back({id,n.data});}
        for(int id=0;id<2;++id){Writer c;const unsigned x=id?192:64;for(unsigned n:{1u,1u,id?0x3f800000u:0u,id?0x3f800000u:0u,x,104u,0u,0u,x,96u,0u,0u,x,88u})c.u32(n);c.u8(std::uint8_t(0xd7+id));base[4].push_back({id,c.data});}}
    if(has_line){for(int n=0;n<(multiple?2:1);++n){Writer l;
        if(kind==Case::EmptyLC)l.i32(0);else if(multiple){l.i32(repeated_member&&n==0?2:1);l.i32(4+n);l.i32(1);if(repeated_member&&n==0){l.i32(4);l.i32(1);}}else{l.i32(repeated_member?3:2);for(int id:{4,5}){l.i32(id);l.i32(1);}if(repeated_member){l.i32(4);l.i32(1);}}
        l.u32(0x41000000);l.u64(0xffffffff00000000ull);for(int b:multiple?line_boxes[n]:std::array<int,4>{55,87,202,106})l.i32(b);l.u8(std::uint8_t(0xe8+n));base[5].push_back({n?second_line:first_line,l.data});}}
    face[0].push_back({0,loop({{3,0},{2,0},{1,0},{0,0}},1,{32,32,225,225})});
    if(!dissolved)face[0].push_back({1,repeated_side?loop({{4,1},{5,1},{5,0},{4,0},{4,1}},0,{64,96,193,97}):loop({{4,1},{5,1},{5,0},{4,0}},0,{64,96,193,97})});
    Writer r0;r0.section(loop({{0,1},{1,1},{2,1},{3,1}},0,{32,32,225,225}));if(dissolved)refs(r0,{});else refs(r0,{1});refs(r0,{0,1,2});r0.u8(0xa5);face[1].push_back({0,r0.data});
    Writer r1;r1.section(loop({},1,{}));refs(r1,{0});refs(r1,{});r1.u8(0xea);face[1].push_back({1,r1.data});
    for(int id=0;id<3;++id){Writer f;f.i32(0);f.u32((id==marked_face&&(kind==Case::FullPendingOnly||kind==Case::FullCombined)?0x10000u:0u)|(id==0?1u:id==1?2u:4u));if(id==0)f.u64(0xffff00000000ffffull);else f.i32(0);f.u8(0xa6);face[2].push_back({id,f.data});}
    for(int id:{0,1}){Writer n;n.u16(0);n.u16(0);n.u16(65535);n.u16(65535);n.u32(id?0x3f800000:0);n.u8(std::uint8_t(0xe1+id));face[3].push_back({id,n.data});}
    Writer g;g.u32(0x55aa0001);refs(g,{0,1});refs(g,{1});for(int n:{32,32,224,32})g.i32(n);g.u32(0x7fc12345);g.u8(0xe3);face[4].push_back({0,g.data});face[5].push_back({0,texture()});
    auto h=wire_h(kind,select208?false:after,multiple,sparse,warm);if(select208&&after&&selected&&!line_absent_source(kind))h[5]=warm>=-1?warm:multiple?(sparse?83:1):(sparse?47:-1);if(retained_width){h[1]=3;h[4]=1;}Writer bh,fh;for(int i=0;i<6;++i)bh.i32(h[i]);bh.u8(0xa7);for(int i=6;i<12;++i)fh.i32(h[i]);fh.u8(0xa8);
    Writer core;core.section(bh.data);core.section(fh.data);core.section(pools(base));core.section(pools(face));core.u8(0xa9);
    Writer top,bs,border;if(dissolved){refs(top,{0,1,2,3});refs(top,{0,1,2,3});}else{refs(top,{0,1,2,3,4,5,6});refs(top,{0,1,2,3,4,5});}top.u8(0xba);bs.section(top.data);refs(bs,{0,1});bs.u8(0xbb);border.section(common(0,0,0,2304,false,false));border.section(bs.data);border.u8(0xbc);
    Writer owner;owner.section(core.data);owner.section(border.data);owner.u8(0xbd);
    Writer paint,line,gradient,tex,second;refs(paint,{0});refs(paint,{});refs(paint,{});paint.u8(0xbe);if(has_line)refs(line,{first_line});else refs(line,{});line.u8(0xc7);if(has_line)refs(second,{second_line});else refs(second,{});second.u8(0xc8);refs(gradient,{1});refs(gradient,{0});refs(gradient,{});gradient.u8(0xbf);refs(tex,{2});refs(tex,{});refs(tex,{0});tex.u8(0xc0);
    Writer planes;planes.i32(multiple?5:4);planes.i32(0);const std::array<unsigned,5> tags{alias,0x22100001,0x22100001,0x22100002,alias};const std::array<Bytes,5> payload{line.data,paint.data,gradient.data,tex.data,second.data};
    for(int i=0;i<(multiple?5:4);++i){Writer p;const bool is_pure=i==0||i==4;const bool scope=is_pure?!select208&&after&&selected:true;p.section(common(0,0,0,2304,i<2||(i==4&&kind!=Case::FullNoSelected),is_pure&&selected,scope,i+1));p.section(payload[i]);p.u8(0x93);planes.u32(tags[i]);planes.section(p.data);}planes.u8(0x94);
    Writer b;const auto length=[&](double value){b.f64(value);b.i32(0);b.f64(144);};length(16);length(16);b.i32(0);for(int i=2;i<14;++i)length(i);b.f64(100);length(16);length(16);b.f64(144);b.f64(144);b.i32(0);b.u8(0x92);
    Writer layer;layer.section(common(16,16,depth,144,true,true,true));layer.section(owner.data);layer.section(planes.data);layer.u8(0x95);Writer layers;layers.i32(1);layers.i32(0);layers.u32(select208?0x20800000:0x21200000);layers.section(layer.data);layers.u8(0x96);
    Writer out;out.raw(ascii("CCEL"));out.u16(0x100);out.section(Bytes{0xca,0xfe});out.section(b.data);out.section(layers.data);out.u8(0x97);return out.data;
}
inline Bytes source(int depth,unsigned alias,Case c,bool multiple=false,bool sparse=false,int warm=-2,int marked_face=0,bool repeated_side=false,bool retained_width=false,bool repeated_member=false){return fixture(depth,alias,c,false,multiple,sparse,warm,marked_face,repeated_side,retained_width,repeated_member);}
inline Bytes want(int depth,unsigned alias,Case c,bool multiple=false,bool sparse=false,int warm=-2,int marked_face=0,bool repeated_side=false,bool retained_width=false,bool repeated_member=false){return fixture(depth,alias,c,true,multiple,sparse,warm,marked_face,repeated_side,retained_width,repeated_member);}
inline std::vector<Pixel> want_rgba(){std::vector<Pixel> p(256);for(int y=2;y<14;++y)for(int x=2;x<14;++x)p[std::size_t(y)*16+x]=Pixel::rgba8(255,0,0);return p;}
inline std::vector<Pixel> want_thumbnail_rgba(int side){if(side!=96&&side!=48&&side!=120)throw std::invalid_argument("Independent thumbnail side");std::vector<Pixel> p(std::size_t(side)*std::size_t(side),Pixel::rgba8(255,255,255));const int begin=side/8,end=side*7/8;for(int y=begin;y<end;++y)for(int x=begin;x<end;++x)p[std::size_t(y)*std::size_t(side)+std::size_t(x)]=Pixel::rgba8(255,0,0);return p;}
struct ExpectedResult {bool performed{};unsigned erased_lines{};VectorBounds changed{},context{};};
inline ExpectedResult result(Case c,bool multiple=false){const bool release=releases_lc(c);return {release,release?(multiple?2u:1u):0u,release?lc_saved:VectorBounds{},(c==Case::FullPendingOnly||c==Case::FullCombined)?VectorBounds{32,32,225,225}:release?lc_saved:VectorBounds{}};}
}
