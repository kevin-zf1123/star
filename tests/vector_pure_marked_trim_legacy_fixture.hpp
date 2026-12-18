#pragma once
// Independent positional CEL oracle for future Paint212 Pure-Line Clear
// FullPlane, contain and marked Trim leaves. Neither the Clear/Eraser/Integrator nor a geometry encoder is
// used to manufacture source/want. This is static-source evidence, not a native
// executable golden. A separate codec/normal-render probe invokes no editor;
// Clear/Eraser/history execution remains deferred until the batch gate.
// Future-only FullPlane/contain/markedTrim inputs and complete expected CEL.
// No new command executes in the probe; expected values are hand-framed.
// FullPlane100 resolves5DBAD0(marked1,forward0)->5DB770(arg20=1)->5DA7E0,
// NOT5DA2F0. No ALL-Line count or bit40 clearing belongs to this profile.
// The public command/history outputs remain hypotheses pending a later gate.
#include "retas/document.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/fill.hpp"
#include <array>
#include <initializer_list>

namespace pure_marked_trim_legacy_fixture {
constexpr std::size_t active_pure_plane=0;
constexpr std::size_t visible_paint_plane=1;
using namespace retas;
using Pools=std::array<std::vector<std::pair<int,Bytes>>,6>;
constexpr std::array<int,12> source_h{6,-1,5,5,-1,0,1,1,2,1,0,0};
enum class Case { FullSoft, FullEmptyMarker, FullNoSelected, FullPendingOnly,
    ContainRectHit, ContainRectMiss, ContainMaskHit, ContainMaskPartialMiss,
    MarkedContainPartial, TrimNoMark, TrimAll, TrimPartialFirst, SpatialTrimWinsPoint };
constexpr std::array cases{Case::FullSoft,Case::FullEmptyMarker,Case::FullNoSelected,Case::FullPendingOnly,
    Case::ContainRectHit,Case::ContainRectMiss,Case::ContainMaskHit,Case::ContainMaskPartialMiss,
    Case::MarkedContainPartial,Case::TrimNoMark,Case::TrimAll,Case::TrimPartialFirst,Case::SpatialTrimWinsPoint};
inline bool full(Case c){return c==Case::FullSoft||c==Case::FullEmptyMarker||c==Case::FullNoSelected||c==Case::FullPendingOnly;}
inline bool line_absent_source(Case c){return c==Case::FullEmptyMarker||c==Case::FullPendingOnly;}
inline bool releases_lc(Case c){return c==Case::FullSoft||c==Case::ContainRectHit||c==Case::ContainMaskHit||c==Case::MarkedContainPartial||c==Case::TrimAll||c==Case::TrimPartialFirst||c==Case::SpatialTrimWinsPoint;}
inline std::uint32_t caller_flags(Case c){if(full(c))return 0x100;if(c==Case::MarkedContainPartial)return 0x104;
    if(c==Case::TrimNoMark||c==Case::TrimAll||c==Case::TrimPartialFirst)return 0x110;
    if(c==Case::SpatialTrimWinsPoint)return 0x111;return 0x105;}
inline std::array<int,12> wire_h(Case c,bool after){auto h=source_h;if(line_absent_source(c))h[5]=-1;
    if(after&&releases_lc(c))h[5]=-1;if(after&&c==Case::TrimPartialFirst){h[4]=0;h[5]=1;}
    if(after&&c==Case::FullPendingOnly)h[6]=0;return h;}
inline std::array<std::optional<int>,12> want_runtime_h(Case c){std::array<std::optional<int>,12> h{};
    if(releases_lc(c))h[5]=-1;if(c==Case::TrimPartialFirst){h[4]=0;h[5]=1;}
    if(c==Case::FullPendingOnly){h[0]=6;h[2]=5;h[3]=5;h[6]=0;}return h;}
constexpr std::array<int,12> released_h{6,-1,5,5,-1,-1,1,1,2,1,0,0};
constexpr VectorBounds lc_saved{55,87,202,106};
constexpr std::array<Rect,2> carrier_work{{{3,5,11,3},{3,5,11,3}}};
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
inline Bytes fixture(int depth,unsigned alias,Case kind,bool after){
    Pools base,face;
    const bool dissolved=after&&kind==Case::FullPendingOnly;
    const bool partial=after&&kind==Case::TrimPartialFirst;
    const bool has_line=!line_absent_source(kind)&&!(after&&releases_lc(kind));
    constexpr std::array<std::array<int,2>,7> xy{{{32,32},{224,32},{224,224},{32,224},{64,96},{128,96},{192,96}}};
    constexpr std::array<std::array<int,2>,6> ends{{{0,1},{1,2},{2,3},{3,0},{4,5},{5,6}}};
    constexpr std::array<std::array<int,4>,6> boxes{{{32,32,225,33},{224,32,225,225},{32,224,225,225},{32,32,33,225},{64,96,129,97},{128,96,193,97}}};
    constexpr std::array<std::array<int,4>,2> line_boxes{{{55,87,138,106},{119,87,202,106}}};
    for(int id=0;id<(dissolved?4:7);++id){Writer v;v.i32(xy[id][0]);v.i32(xy[id][1]);switch(id){case 0:refs(v,{0,3});break;case 1:refs(v,{1,0});break;case 2:refs(v,{2,1});break;case 3:refs(v,{3,2});break;case 4:refs(v,{4});break;case 5:refs(v,{4,5});break;case 6:refs(v,{5});break;}v.u8(0xa1);base[0].push_back({id,v.data});}
    for(int id=0;id<(dissolved?4:6);++id){const auto e=ends[id];Writer s;s.i32(e[0]);s.i32(e[1]);s.i32((xy[e[0]][0]+xy[e[1]][0])/2);s.i32((xy[e[0]][1]+xy[e[1]][1])/2);s.i32(id);refs(s,{});s.u8(0xa2);base[2].push_back({id,s.data});
        Writer m;refs(m,{id});unsigned flags=0x43;
        if(kind==Case::FullPendingOnly&&id>=4)flags=3;
        if(id>=4&&(kind==Case::TrimAll||(after&&kind==Case::FullSoft)))flags|=0x10000;
        if(id==4&&(kind==Case::MarkedContainPartial||kind==Case::TrimPartialFirst))flags|=0x10000;
        if(partial&&id==5)flags|=0x10;m.u32(flags);
        m.i32(id>=4?(has_line?0:partial&&id==5?1:-1):-1);
        if(id<4){m.i32(0);m.i32(0);m.i32(1);m.i32(0);}else{m.i32(0);m.i32(1);m.i32(0);m.i32(1);}
        for(int n:boxes[id])m.i32(n);for(int n:id<4?std::array<int,4>{0,0,0,0}:line_boxes[id-4])m.i32(n);m.i32(partial&&id==5?0:-1);m.i32(-1);m.u8(0xa3);base[3].push_back({id,m.data});
    }
    // Source0 retires; straight retained MC5 creates LC1 before source. At the
    // marked->kept junction native5B7760(start1) creates CP0 with90-degree
    // sampled lanes: t=0, anchor(128,104)/(128,88), middle(128,96).
    if(partial){Writer cp;for(unsigned n:{1u,1u,0u,0u,128u,104u,0u,0u,128u,96u,0u,0u,128u,88u})cp.u32(n);base[4].push_back({0,cp.data});}
    if(has_line||partial){Writer l;if(partial){l.i32(1);l.i32(5);l.i32(1);}else{l.i32(2);for(int id:{4,5}){l.i32(id);l.i32(1);}}l.u32(0x41000000);l.u64(0xffffffff00000000ull);for(int n:partial?std::array<int,4>{119,87,202,106}:std::array<int,4>{55,87,202,106})l.i32(n);if(!partial)l.u8(0xe8);base[5].push_back({partial?1:0,l.data});}
    face[0].push_back({0,loop({{3,0},{2,0},{1,0},{0,0}},1,{32,32,225,225})});
    if(!dissolved)face[0].push_back({1,loop({{4,1},{5,1},{5,0},{4,0}},0,{64,96,193,97})});
    Writer r0;r0.section(loop({{0,1},{1,1},{2,1},{3,1}},0,{32,32,225,225}));if(dissolved)refs(r0,{});else refs(r0,{1});refs(r0,{0,1,2});r0.u8(0xa5);face[1].push_back({0,r0.data});
    Writer r1;r1.section(loop({},1,{}));refs(r1,{0});refs(r1,{});r1.u8(0xea);face[1].push_back({1,r1.data});
    for(int id=0;id<3;++id){Writer f;f.i32(0);f.u32((id==0&&kind==Case::FullPendingOnly?0x10000u:0u)|(id==0?1u:id==1?2u:4u));if(id==0)f.u64(0xffff00000000ffffull);else f.i32(0);f.u8(0xa6);face[2].push_back({id,f.data});}
    for(int id:{0,1}){Writer n;n.u16(0);n.u16(0);n.u16(65535);n.u16(65535);n.u32(id?0x3f800000:0);n.u8(std::uint8_t(0xe1+id));face[3].push_back({id,n.data});}
    Writer g;g.u32(0x55aa0001);refs(g,{0,1});refs(g,{1});for(int n:{32,32,224,32})g.i32(n);g.u32(0x7fc12345);g.u8(0xe3);face[4].push_back({0,g.data});face[5].push_back({0,texture()});
    const auto h=wire_h(kind,after);Writer bh,fh;for(int i=0;i<6;++i)bh.i32(h[i]);bh.u8(0xa7);for(int i=6;i<12;++i)fh.i32(h[i]);fh.u8(0xa8);
    Writer core;core.section(bh.data);core.section(fh.data);core.section(pools(base));core.section(pools(face));core.u8(0xa9);
    Writer top,bs,border;if(dissolved){refs(top,{0,1,2,3});refs(top,{0,1,2,3});}else{refs(top,{0,1,2,3,4,5,6});refs(top,{0,1,2,3,4,5});}top.u8(0xba);bs.section(top.data);refs(bs,{0,1});bs.u8(0xbb);border.section(common(0,0,0,2304,false,false));border.section(bs.data);border.u8(0xbc);
    Writer owner;owner.section(core.data);owner.section(border.data);owner.u8(0xbd);
    Writer paint,line,gradient,tex;refs(paint,{0});refs(paint,{});refs(paint,{});paint.u8(0xbe);if(partial)refs(line,{1});else if(has_line)refs(line,{0});else refs(line,{});line.u8(0xc7);refs(gradient,{1});refs(gradient,{0});refs(gradient,{});gradient.u8(0xbf);refs(tex,{2});refs(tex,{});refs(tex,{0});tex.u8(0xc0);
    Writer planes;planes.i32(4);planes.i32(0);const std::array<unsigned,4> tags{alias,0x22100001,0x22100001,0x22100002};const std::array<Bytes,4> payload{line.data,paint.data,gradient.data,tex.data};
    const bool selected=kind!=Case::FullNoSelected&&kind!=Case::FullPendingOnly;
    for(int i=0;i<4;++i){Writer p;const bool scope=i==0&&full(kind)?after&&selected:true;p.section(common(0,0,0,2304,i<2,i==0&&selected,scope,i+1));p.section(payload[i]);p.u8(0x93);planes.u32(tags[i]);planes.section(p.data);}planes.u8(0x94);
    Writer b;const auto length=[&](double value){b.f64(value);b.i32(0);b.f64(144);};length(16);length(16);b.i32(0);for(int i=2;i<14;++i)length(i);b.f64(100);length(16);length(16);b.f64(144);b.f64(144);b.i32(0);b.u8(0x92);
    Writer layer;layer.section(common(16,16,depth,144,true,true,true));layer.section(owner.data);layer.section(planes.data);layer.u8(0x95);Writer layers;layers.i32(1);layers.i32(0);layers.u32(0x21200000);layers.section(layer.data);layers.u8(0x96);
    Writer out;out.raw(ascii("CCEL"));out.u16(0x100);out.section(Bytes{0xca,0xfe});out.section(b.data);out.section(layers.data);out.u8(0x97);return out.data;
}
inline Bytes source(int depth,unsigned alias,Case c){return fixture(depth,alias,c,false);}
inline Bytes want(int depth,unsigned alias,Case c){return fixture(depth,alias,c,true);}
inline std::vector<Pixel> want_rgba(){std::vector<Pixel> p(256);for(int y=2;y<14;++y)for(int x=2;x<14;++x)p[std::size_t(y)*16+x]=Pixel::rgba8(255,0,0);return p;}
inline std::vector<Pixel> want_thumbnail_rgba(int side){if(side!=96&&side!=48&&side!=120)throw std::invalid_argument("Independent thumbnail side");std::vector<Pixel> p(std::size_t(side)*std::size_t(side),Pixel::rgba8(255,255,255));const int begin=side/8,end=side*7/8;for(int y=begin;y<end;++y)for(int x=begin;x<end;++x)p[std::size_t(y)*std::size_t(side)+std::size_t(x)]=Pixel::rgba8(255,0,0);return p;}
inline RegionSelection selection(Case c){RegionSelection s;s.carrier_size={16,16};
    if(full(c)){s.state=SelectionLayerState::FullPlane;s.bounds={0,0,16,16};return s;}
    if(!(caller_flags(c)&1))return s;s.state=SelectionLayerState::Rectangle;s.bounds=c==Case::ContainRectMiss?Rect{6,5,5,3}:Rect{3,5,11,3};
    if(c==Case::ContainMaskHit||c==Case::ContainMaskPartialMiss){s.state=SelectionLayerState::Mask;BinaryMask m(16,16);for(int y=5;y<8;++y)for(int x=3;x<14;++x)if(y!=6||c==Case::ContainMaskHit||x<9)m.set(x,y);s.mask=std::make_shared<const BinaryMask>(m);}return s;
}
struct ExpectedResult {bool performed{},storage_changed{},history_required{true};unsigned erased_lines{},created_lines{};VectorBounds immediate{},broad_context{};};
inline ExpectedResult result(Case c){const bool release=releases_lc(c);const bool marker=c==Case::FullEmptyMarker;const bool pending=c==Case::FullPendingOnly;return {release,release||marker||pending,true,release?1u:0u,c==Case::TrimPartialFirst?1u:0u,release?lc_saved:VectorBounds{},pending?VectorBounds{32,32,225,225}:release?lc_saved:VectorBounds{}};}
// Opaque input CA FE preview is retained by unchanged ExactRaw. Canonical save
// refreshes preview. Compare all post-preview persistent sections to hand bytes,
// second canonical reopen stability, and all independent thumbnail pixels.
// Codec/normal render validate these literal candidates, not Clear execution.
}
