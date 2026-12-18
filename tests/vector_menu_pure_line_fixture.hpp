#pragma once
// Independent positional CEL oracle for the proposed Paint212 Pure-Line Clear
// nonFull leaf. Neither the Clear/Eraser/Integrator nor a geometry encoder is
// used to manufacture source/want. This is static-source evidence, not a native
// executable golden. A separate codec/normal-render probe invokes no editor;
// This test consumes those literals through the private Clear leaf below;
// public history is verified by the command owner separately.
// v2 corrects only physical child framing (Pure0/Paint1, active0, ordinals1..4)
// and adds independent canonical-thumbnail pixels. v1 remains unchanged.
#include "retas/document.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/fill.hpp"
#include <array>
#include <initializer_list>

namespace pure_clear_research_v2 {
using namespace retas;
using Pools=std::array<std::vector<std::pair<int,Bytes>>,6>;
enum class Case { NoMark, PartialMCMark, ActualMaskHit, ActualMaskMiss };
constexpr std::array<int,12> source_h{6,-1,5,5,-1,0,1,1,2,1,0,0};
constexpr std::array<int,12> released_h{6,-1,5,5,-1,-1,1,1,2,1,0,0};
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
inline Bytes fixture(int depth=64,unsigned alias=0x21110001,Case selected=Case::NoMark,bool removed=false,unsigned owner_family=0x21200000){
    Pools base,face;
    constexpr std::array<std::array<int,2>,7> xy{{{32,32},{224,32},{224,224},{32,224},{64,96},{128,96},{192,96}}};
    constexpr std::array<std::array<int,2>,6> ends{{{0,1},{1,2},{2,3},{3,0},{4,5},{5,6}}};
    constexpr std::array<std::array<int,4>,6> boxes{{{32,32,225,33},{224,32,225,225},{32,224,225,225},{32,32,33,225},{64,96,129,97},{128,96,193,97}}};
    constexpr std::array<std::array<int,4>,2> line_boxes{{{55,87,138,106},{119,87,202,106}}};
    for(int id=0;id<7;++id){Writer v;v.i32(xy[id][0]);v.i32(xy[id][1]);switch(id){case 0:refs(v,{0,3});break;case 1:refs(v,{1,0});break;case 2:refs(v,{2,1});break;case 3:refs(v,{3,2});break;case 4:refs(v,{4});break;case 5:refs(v,{4,5});break;case 6:refs(v,{5});break;}v.u8(0xa1);base[0].push_back({id,v.data});}
    for(int id=0;id<6;++id){const auto e=ends[id];Writer s;s.i32(e[0]);s.i32(e[1]);s.i32((xy[e[0]][0]+xy[e[1]][0])/2);s.i32((xy[e[0]][1]+xy[e[1]][1])/2);s.i32(id);refs(s,{});s.u8(0xa2);base[2].push_back({id,s.data});
        Writer m;refs(m,{id});m.u32(0x43u|(selected==Case::PartialMCMark&&id==4?0x10000u:0u));m.i32(id>=4&&!removed?0:-1);
        if(id<4){m.i32(0);m.i32(0);m.i32(1);m.i32(0);}else{m.i32(0);m.i32(1);m.i32(0);m.i32(1);}
        for(int n:boxes[id])m.i32(n);for(int n:id<4?std::array<int,4>{0,0,0,0}:line_boxes[id-4])m.i32(n);m.i32(-1);m.i32(-1);m.u8(0xa3);base[3].push_back({id,m.data});
    }
    if(!removed){Writer l;l.i32(2);for(int id:{4,5}){l.i32(id);l.i32(1);}l.u32(0x41000000);l.u64(0xffffffff00000000ull);for(int n:{55,87,202,106})l.i32(n);l.u8(0xe8);base[5].push_back({0,l.data});}
    face[0].push_back({0,loop({{3,0},{2,0},{1,0},{0,0}},1,{32,32,225,225})});
    face[0].push_back({1,loop({{4,1},{5,1},{5,0},{4,0}},0,{64,96,193,97})});
    Writer r0;r0.section(loop({{0,1},{1,1},{2,1},{3,1}},0,{32,32,225,225}));refs(r0,{1});refs(r0,{0,1,2});r0.u8(0xa5);face[1].push_back({0,r0.data});
    Writer r1;r1.section(loop({},1,{}));refs(r1,{0});refs(r1,{});r1.u8(0xea);face[1].push_back({1,r1.data});
    for(int id=0;id<3;++id){Writer f;f.i32(0);f.u32(id==0?1:id==1?2:4);if(id==0)f.u64(0xffff00000000ffffull);else f.i32(0);f.u8(0xa6);face[2].push_back({id,f.data});}
    for(int id:{0,1}){Writer n;n.u16(0);n.u16(0);n.u16(65535);n.u16(65535);n.u32(id?0x3f800000:0);n.u8(std::uint8_t(0xe1+id));face[3].push_back({id,n.data});}
    Writer g;g.u32(0x55aa0001);refs(g,{0,1});refs(g,{1});for(int n:{32,32,224,32})g.i32(n);g.u32(0x7fc12345);g.u8(0xe3);face[4].push_back({0,g.data});face[5].push_back({0,texture()});
    Writer bh,fh;for(int h:removed?std::array<int,6>{6,-1,5,5,-1,-1}:std::array<int,6>{6,-1,5,5,-1,0})bh.i32(h);bh.u8(0xa7);for(int h:{1,1,2,1,0,0})fh.i32(h);fh.u8(0xa8);
    Writer core;core.section(bh.data);core.section(fh.data);core.section(pools(base));core.section(pools(face));core.u8(0xa9);
    Writer top,bs,border;refs(top,{0,1,2,3,4,5,6});refs(top,{0,1,2,3,4,5});top.u8(0xba);bs.section(top.data);refs(bs,{0,1});bs.u8(0xbb);border.section(common(0,0,0,2304,false,false));border.section(bs.data);border.u8(0xbc);
    Writer owner;owner.section(core.data);owner.section(border.data);owner.u8(0xbd);
    Writer paint,line,gradient,tex;refs(paint,{0});refs(paint,{});refs(paint,{});paint.u8(0xbe);if(removed)refs(line,{});else refs(line,{0});line.u8(0xc7);refs(gradient,{1});refs(gradient,{0});refs(gradient,{});gradient.u8(0xbf);refs(tex,{2});refs(tex,{});refs(tex,{0});tex.u8(0xc0);
    Writer planes;planes.i32(4);planes.i32(0);const std::array<unsigned,4> tags{alias,0x22100001,0x22100001,0x22100002};const std::array<Bytes,4> payload{line.data,paint.data,gradient.data,tex.data};
    for(int i=0;i<4;++i){Writer p;p.section(common(0,0,0,2304,i<2,i==0,true,i+1));p.section(payload[i]);p.u8(0x93);planes.u32(tags[i]);planes.section(p.data);}planes.u8(0x94);
    Writer b;const auto length=[&](double value){b.f64(value);b.i32(0);b.f64(144);};length(16);length(16);b.i32(0);for(int i=2;i<14;++i)length(i);b.f64(100);length(16);length(16);b.f64(144);b.f64(144);b.i32(0);b.u8(0x92);
    Writer layer;layer.section(common(16,16,depth,144,true,true,true));layer.section(owner.data);layer.section(planes.data);layer.u8(0x95);Writer layers;layers.i32(1);layers.i32(0);layers.u32(owner_family);layers.section(layer.data);layers.u8(0x96);
    Writer out;out.raw(ascii("CCEL"));out.u16(0x100);out.section(Bytes{0xca,0xfe});out.section(b.data);out.section(layers.data);out.u8(0x97);return out.data;
}
inline Bytes source(int depth,unsigned alias,Case selected){return fixture(depth,alias,selected,false);}
inline Bytes want(int depth,unsigned alias,Case selected){return fixture(depth,alias,selected,selected==Case::PartialMCMark||selected==Case::ActualMaskHit);}
inline std::array<int,12> want_h(Case selected){return selected==Case::PartialMCMark||selected==Case::ActualMaskHit?released_h:source_h;}
inline std::array<std::optional<int>,12> want_runtime_h(Case selected){
    // decode_cel has no live allocator cursors. Only the released LC pool is
    // subsequently touched; untouched runtime hints remain null, unlike wire H.
    std::array<std::optional<int>,12> h{};if(selected==Case::PartialMCMark||selected==Case::ActualMaskHit)h[5]=-1;return h;
}
inline std::vector<Pixel> want_rgba(){
    // Physical order is PureLine0, PaintFace1, hiddenPaint2/3. Native
    // 62FC10 uses context+630 for both traversal and companion blend policy;
    // modern ordinary reverse/under-compose draws opaque Face1 first. Its
    // full alpha retains red while Line0 is placed beneath it. The Line stored
    // color stays blue and common color stays unchanged. The same-Loop hole
    // emits no Face boundary points, and the complete stroke is inside Face.
    // This independent simple oracle does not assume same-color AA rounding.
    std::vector<Pixel> p(256);for(int y=2;y<14;++y)for(int x=2;x<14;++x)p[std::size_t(y)*16+x]=Pixel::rgba8(255,0,0);return p;
}
inline BinaryMask actual_mask(bool hit){
    // Both masks have the same active extent and caller work rectangle.
    // Only the source curve's actual center row differs; bbox overlap cannot
    // distinguish these samples. Hit has no split events at either endpoint.
    BinaryMask m(16,16);for(int y=5;y<8;++y)if(hit||y!=6)for(int x=3;x<14;++x)m.set(x,y);return m;
}
struct ExpectedResult {bool performed{},storage_changed{},history_required{true};unsigned erased_lines{};VectorBounds immediate{},broad_context{};};
inline ExpectedResult result(Case selected){const bool hit=selected==Case::PartialMCMark||selected==Case::ActualMaskHit;return {hit,hit,true,hit?1u:0u,hit?lc_saved:VectorBounds{},hit?lc_saved:VectorBounds{}};}
// Input preview is deliberately the opaque two-byte CA FE section. ExactRaw
// on an unchanged decode preserves the complete input. Normal/canonical save
// refreshes preview from the normal Paint consumer, so raw input == canonical
// save is not required. All persistent sections after preview must stay byte
// identical to the separately authored source/want literal, and a second
// canonical save/reopen must be stable. The independent preview pixel oracle
// below expects tag1=96-square, tag2=48-square, tag4=120-square, all depth32
// and dpi144: white outside the resized red square, with full alpha.
inline std::vector<Pixel> want_thumbnail_rgba(int side){
    if(side!=96&&side!=48&&side!=120)throw std::invalid_argument("Independent thumbnail side");
    std::vector<Pixel> p(std::size_t(side)*std::size_t(side),Pixel::rgba8(255,255,255));
    const int begin=side/8,end=side*7/8;for(int y=begin;y<end;++y)for(int x=begin;x<end;++x)p[std::size_t(y)*std::size_t(side)+std::size_t(x)]=Pixel::rgba8(255,0,0);return p;
}
//Source/expected wire and all12 H lanes are authored separately. No-mark and
//actual-mask miss still require an unconditional native Paint Clear history
//item after prelude, while immediate/context damage are empty. The mask hit
//fully selects both source MCs, so5B59D0 front-then-last detach allocates noLC.
//Each marked/spatial hit preserves all MC/SC/Loop/Region/Face/material/cache
//fields because MC bit40 makes5BE4F0 skip boundary dissolution. Only LC0,
//MC4/5.line, Pure child's LC occurrence list and pool5 H change.
}
