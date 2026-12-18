#pragma once
// Independent positional CEL literals derived from native5DA9F0/5C7F00,
// 5D7E90,5B59D0 and5C1E10. Source/want framing uses no graph encoder or
// editing helper. Saved caches, pool H, record/owner suffixes and hidden
// gradation/texture consumers are deliberate. These are static-source oracles,
// not pixels captured from the native executable.
#include "retas/document.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/fill.hpp"
#include <array>
#include <initializer_list>

namespace pure_clear_point_state_public16_fixture {
constexpr std::size_t active_pure_plane=0;
constexpr std::size_t visible_paint_plane=1;
using namespace retas;
using Pools=std::array<std::vector<std::pair<int,Bytes>>,6>;
constexpr std::array<int,12> source_h{6,-1,5,5,-1,0,1,1,2,1,0,0};
enum class Case { ContainRectHit, ContainRectMiss, ContainMaskHit, ContainMaskPartialMiss };
constexpr std::array cases{Case::ContainRectHit,Case::ContainRectMiss,Case::ContainMaskHit,Case::ContainMaskPartialMiss};
inline bool hit(Case c){return c==Case::ContainRectHit||c==Case::ContainMaskHit;}
constexpr VectorBounds lc_saved{70,87,151,106};
struct Options {
    bool reverse{},multi{},warm{},sparse{},dissolve{},marked{},retained{},carried{};
    VectorBounds saved{lc_saved};
};
inline bool first_hit(Case c,Options o){return hit(c)||(o.multi&&c==Case::ContainMaskPartialMiss);}
inline std::array<int,12> wire_h(Case c,bool after,Options o={}){auto h=source_h;
    h[5]=o.sparse?83:o.multi?1:0;
    if(o.warm)h[5]=o.sparse?90:8;
    if(after&&hit(c)&&!o.multi&&!o.sparse&&!o.warm)h[5]=-1;
    if(after&&hit(c)&&o.dissolve)h[6]=0;
    if(after&&o.retained){h[0]=7;h[2]=7;h[3]=7;h[4]=1;h[5]=0;if(o.carried&&o.reverse){h[0]=8;h[2]=8;h[3]=8;h[4]=3;h[5]=1;}}
    return h;
}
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
inline Bytes fixture(int depth,unsigned alias,Case kind,bool after,Options options={}){
    Pools base,face;
    const bool dissolved=after&&hit(kind)&&options.dissolve;
    const bool split=after&&options.retained;
    const bool reverse_carry=split&&options.carried&&options.reverse;
    const bool has_line=split||!(after&&first_hit(kind,options));
    const bool has_second=!(after&&hit(kind));
    const int first_id=options.sparse?47:0,second_id=options.sparse?83:1;
    constexpr std::array<std::array<int,2>,7> xy{{{32,32},{224,32},{224,224},{32,224},{79,96},{110,96},{141,96}}};
    constexpr std::array<std::array<int,2>,6> ends{{{0,1},{1,2},{2,3},{3,0},{4,5},{5,6}}};
    constexpr std::array<std::array<int,4>,6> boxes{{{32,32,225,33},{224,32,225,225},{32,224,225,225},{32,32,33,225},{79,96,111,97},{110,96,142,97}}};
    constexpr std::array<std::array<int,4>,2> line_boxes{{{70,87,120,106},{101,87,151,106}}};
    for(int id=0;id<(dissolved?4:7);++id){Writer v;v.i32(xy[id][0]);v.i32(xy[id][1]);switch(id){case 0:refs(v,{0,3});break;case 1:refs(v,{1,0});break;case 2:refs(v,{2,1});break;case 3:refs(v,{3,2});break;case 4:if(reverse_carry)refs(v,{5});else if(split)refs(v,{6});else refs(v,{4});break;case 5:if(reverse_carry)refs(v,{6,8});else if(split)refs(v,{5,7});else refs(v,{4,5});break;case 6:if(reverse_carry)refs(v,{7});else refs(v,{5});break;}v.u8(0xa1);base[0].push_back({id,v.data});}
    if(reverse_carry){Writer a,b;a.i32(149);a.i32(96);refs(a,{6,7});b.i32(85);b.i32(96);refs(b,{5,8});base[0].push_back({7,a.data});base[0].push_back({8,b.data});}
    else if(split){Writer v;v.i32(options.carried?89:76);v.i32(96);refs(v,{6,7});base[0].push_back({7,v.data});}
    for(int id=0;id<(dissolved?4:6);++id){if(split&&(id==4||(reverse_carry&&id==5)))continue;const auto e=ends[id];Writer s;s.i32(e[0]);s.i32(e[1]);s.i32((xy[e[0]][0]+xy[e[1]][0])/2);s.i32((xy[e[0]][1]+xy[e[1]][1])/2);s.i32(id);refs(s,{});s.u8(0xa2);base[2].push_back({id,s.data});
        Writer m;refs(m,{id});unsigned flags=0x43;
        if(options.dissolve&&id>=4)flags=3;
        if(options.marked&&id==4)flags|=0x10000;

        m.u32(flags);
        m.i32(id==4?(has_line?first_id:-1):id==5&&split?-1:id==5?(options.multi?(has_second?second_id:-1):(has_line?first_id:-1)):-1);
        if(id<4){m.i32(0);m.i32(0);m.i32(1);m.i32(0);}else{m.i32(0);m.i32(1);m.i32(0);m.i32(1);}
        for(int n:boxes[id])m.i32(n);for(int n:id<4?std::array<int,4>{0,0,0,0}:line_boxes[id-4])m.i32(n);m.i32(-1);m.i32(-1);m.u8(0xa3);base[3].push_back({id,m.data});
    }
    if(reverse_carry){
        // Native source order MC5 then MC4. Middle detach moves the old MC4
        // to fresh LC1 before LC0; both kept runs have backward selector0.
        const std::array<std::array<int,6>,4> subs{{{5,4,8,74,96,5},{6,5,7,138,96,6},{7,7,6,170,96,7},{8,8,5,106,96,8}}};
        for(auto row:subs){Writer sc;for(int i=1;i<6;++i)sc.i32(row[i]);refs(sc,{});base[2].push_back({row[0],sc.data});}
        const std::array<std::array<int,8>,4> boxes{{{64,96,86,97,56,88,94,105},{128,96,150,97,120,88,158,105},{149,96,193,97,141,88,201,105},{85,96,129,97,77,88,137,105}}};
        for(int id:{5,6,7,8}){Writer m;refs(m,{id});m.u32(id<=6?0x63:0x53);m.i32(id==7?0:id==8?1:-1);for(int n:{0,1,0,1})m.i32(n);for(int n:boxes[std::size_t(id-5)])m.i32(n);m.i32(id==7?1:id==8?3:-1);m.i32(id==5?2:id==6?0:-1);base[3].push_back({id,m.data});}
        const std::array<std::array<unsigned,14>,4> cp{{{1u,1u,1065353216u,1064927128u,149u,88u,0u,0u,149u,96u,0u,0u,148u,104u},{3u,3u,0u,0u,148u,104u,0u,0u,0u,0u,0u,0u,149u,88u},{1u,1u,1057803468u,1057803468u,84u,88u,0u,0u,89u,96u,0u,0u,84u,104u},{3u,3u,0u,0u,84u,104u,0u,0u,0u,0u,0u,0u,84u,88u}}};
        for(int id=0;id<4;++id){Writer w;for(unsigned n:cp[std::size_t(id)])w.u32(n);base[4].push_back({id,w.data});}
    }else if(split){
        // Fixed public16 oracle:31/16 gives ALL n1, Point n3.
        // Hole(5,6) gives code1,t=F32(1/3),node89; next MC starts
        // code0,t0 and skips4 steps over hole(7,6). Hints80,112/80,80.
        for(int id:{6,7}){
            Writer sc;sc.i32(id==6?4:7);sc.i32(id==6?7:5);sc.i32(options.carried?(id==6?84:99):(id==6?70:102));sc.i32(96);sc.i32(id);refs(sc,{});base[2].push_back({id,sc.data});
            Writer m;refs(m,{id});m.u32(id==6?0x63:0x53);m.i32(id==6?-1:0);for(int n:{0,1,0,1})m.i32(n);
            for(int n:options.carried?(id==6?std::array<int,8>{79,96,90,97,71,88,98,105}:std::array<int,8>{89,96,111,97,81,88,119,105}):(id==6?std::array<int,8>{64,96,77,97,56,88,85,105}:std::array<int,8>{76,96,129,97,68,88,137,105}))m.i32(n);
            m.i32(id==6?-1:1);m.i32(id==6?0:-1);base[3].push_back({id,m.data});
        }
        Writer left,right;if(options.carried){
            for(unsigned n:{1u,1u,1057803468u,1057803468u,84u,88u,0u,0u,89u,96u,0u,0u,84u,104u})left.u32(n);
            for(unsigned n:{3u,3u,0u,0u,84u,104u,0u,0u,0u,0u,0u,0u,84u,88u})right.u32(n);
        }else{for(unsigned n:{1u,1u,1063489077u,1063489080u,74u,88u,0u,0u,76u,96u,0u,0u,74u,104u})left.u32(n);
        for(unsigned n:{3u,3u,0u,0u,74u,104u,0u,0u,0u,0u,0u,0u,74u,88u})right.u32(n);}
        base[4].push_back({0,left.data});base[4].push_back({1,right.data});
    }
    {
        const auto add_line=[&](int id,std::initializer_list<std::array<int,2>> members,VectorBounds box,std::uint8_t tail,bool suffix=true){
            Writer l;l.i32(int(members.size()));for(auto m:members){l.i32(m[0]);l.i32(m[1]);}
            l.u32(0x41000000);l.u64(0xffffffff00000000ull);for(int n:{box.left,box.top,box.right,box.bottom})l.i32(n);if(suffix)l.u8(tail);base[5].push_back({id,l.data});
        };
        if(reverse_carry){add_line(0,{{7,0}},{141,88,201,105},0xe8);add_line(1,{{8,0}},{77,88,137,105},0,false);}
        else if(split)add_line(0,{{7,options.reverse?0:1}},{options.carried?81:68,88,options.carried?119:137,105},0xe8);
        else if(options.multi){if(has_line)add_line(first_id,{{4,options.reverse?0:1}},{55,87,138,106},0xe8);if(has_second)add_line(second_id,{{5,options.reverse?0:1}},{119,87,202,106},0xd7);}
        else if(has_line&&options.reverse)add_line(first_id,{{5,0},{4,0}},options.saved,0xe8);
        else if(has_line)add_line(first_id,{{4,1},{5,1}},options.saved,0xe8);
    }
    face[0].push_back({0,loop({{3,0},{2,0},{1,0},{0,0}},1,{32,32,225,225})});
    if(reverse_carry)face[0].push_back({1,loop({{5,1},{8,1},{6,1},{7,1},{7,0},{6,0},{8,0},{5,0}},0,{79,96,142,97})});
    else if(split)face[0].push_back({1,loop({{6,1},{7,1},{5,1},{5,0},{7,0},{6,0}},0,{79,96,142,97})});
    else if(!dissolved)face[0].push_back({1,loop({{4,1},{5,1},{5,0},{4,0}},0,{79,96,142,97})});
    Writer r0;r0.section(loop({{0,1},{1,1},{2,1},{3,1}},0,{32,32,225,225}));if(dissolved)refs(r0,{});else refs(r0,{1});refs(r0,{0,1,2});r0.u8(0xa5);face[1].push_back({0,r0.data});
    Writer r1;r1.section(loop({},1,{}));refs(r1,{0});refs(r1,{});r1.u8(0xea);face[1].push_back({1,r1.data});
    for(int id=0;id<3;++id){Writer f;f.i32(0);f.u32((id==0?1u:id==1?2u:4u));if(id==0)f.u64(0xffff00000000ffffull);else f.i32(0);f.u8(0xa6);face[2].push_back({id,f.data});}
    for(int id:{0,1}){Writer n;n.u16(0);n.u16(0);n.u16(65535);n.u16(65535);n.u32(id?0x3f800000:0);n.u8(std::uint8_t(0xe1+id));face[3].push_back({id,n.data});}
    Writer g;g.u32(0x55aa0001);refs(g,{0,1});refs(g,{1});for(int n:{32,32,224,32})g.i32(n);g.u32(0x7fc12345);g.u8(0xe3);face[4].push_back({0,g.data});face[5].push_back({0,texture()});
    const auto h=wire_h(kind,after,options);Writer bh,fh;for(int i=0;i<6;++i)bh.i32(h[i]);bh.u8(0xa7);for(int i=6;i<12;++i)fh.i32(h[i]);fh.u8(0xa8);
    Writer core;core.section(bh.data);core.section(fh.data);core.section(pools(base));core.section(pools(face));core.u8(0xa9);
    Writer top,bs,border;if(dissolved){refs(top,{0,1,2,3});refs(top,{0,1,2,3});}else if(reverse_carry){refs(top,{0,1,2,3,4,5,6,7,8});refs(top,{0,1,2,3,6,7,5,8});}else if(split){refs(top,{0,1,2,3,4,5,6,7});refs(top,{0,1,2,3,5,6,7});}else{refs(top,{0,1,2,3,4,5,6});refs(top,{0,1,2,3,4,5});}top.u8(0xba);bs.section(top.data);refs(bs,{0,1});bs.u8(0xbb);border.section(common(0,0,0,2304,false,false));border.section(bs.data);border.u8(0xbc);
    Writer owner;owner.section(core.data);owner.section(border.data);owner.u8(0xbd);
    Writer paint,line,gradient,tex;refs(paint,{0});refs(paint,{});refs(paint,{});paint.u8(0xbe);if(reverse_carry)refs(line,{1,0});else if(has_line)refs(line,{first_id});else refs(line,{});line.u8(0xc7);refs(gradient,{1});refs(gradient,{0});refs(gradient,{});gradient.u8(0xbf);refs(tex,{2});refs(tex,{});refs(tex,{0});tex.u8(0xc0);
    Writer planes;planes.i32(options.multi?5:4);planes.i32(0);const std::array<unsigned,4> tags{alias,0x22100001,0x22100001,0x22100002};const std::array<Bytes,4> payload{line.data,paint.data,gradient.data,tex.data};
    const bool selected=true;
    for(int i=0;i<4;++i){if(options.multi&&i==1){Writer second,p;refs(second,has_second?std::initializer_list<int>{second_id}:std::initializer_list<int>{});second.u8(0xd8);p.section(common(0,0,0,2304,true,true,true,2));p.section(second.data);p.u8(0x93);planes.u32(alias);planes.section(p.data);}Writer p;const bool scope=true;p.section(common(0,0,0,2304,i<2,i==0&&selected,scope,i+1+(options.multi&&i>=1?1:0)));p.section(payload[i]);p.u8(0x93);planes.u32(tags[i]);planes.section(p.data);}planes.u8(0x94);
    Writer b;const auto length=[&](double value){b.f64(value);b.i32(0);b.f64(144);};length(16);length(16);b.i32(0);for(int i=2;i<14;++i)length(i);b.f64(100);length(16);length(16);b.f64(144);b.f64(144);b.i32(0);b.u8(0x92);
    Writer layer;layer.section(common(16,16,depth,144,true,true,true));layer.section(owner.data);layer.section(planes.data);layer.u8(0x95);Writer layers;layers.i32(1);layers.i32(0);layers.u32(0x21200000);layers.section(layer.data);layers.u8(0x96);
    Writer out;out.raw(ascii("CCEL"));out.u16(0x100);out.section(Bytes{0xca,0xfe});out.section(b.data);out.section(layers.data);out.u8(0x97);return out.data;
}
inline Bytes source_variant(int depth,unsigned alias,Case c,Options o={}){return fixture(depth,alias,c,false,o);}
inline Bytes want_variant(int depth,unsigned alias,Case c,Options o={}){return fixture(depth,alias,c,true,o);}
inline std::vector<Pixel> want_rgba(){std::vector<Pixel> p(256);for(int y=2;y<14;++y)for(int x=2;x<14;++x)p[std::size_t(y)*16+x]=Pixel::rgba8(255,0,0);return p;}
inline std::vector<Pixel> want_thumbnail_rgba(int side){if(side!=96&&side!=48&&side!=120)throw std::invalid_argument("Independent thumbnail side");std::vector<Pixel> p(std::size_t(side)*std::size_t(side),Pixel::rgba8(255,255,255));const int begin=side/8,end=side*7/8;for(int y=begin;y<end;++y)for(int x=begin;x<end;++x)p[std::size_t(y)*std::size_t(side)+std::size_t(x)]=Pixel::rgba8(255,0,0);return p;}
inline RegionSelection selection_variant(Case c){RegionSelection s;s.carrier_size={16,16};s.state=SelectionLayerState::Rectangle;s.bounds=c==Case::ContainRectMiss?Rect{6,5,5,3}:Rect{3,5,11,3};
    if(c==Case::ContainMaskHit||c==Case::ContainMaskPartialMiss){s.state=SelectionLayerState::Mask;BinaryMask m(16,16);for(int y=5;y<8;++y)for(int x=3;x<14;++x)if(y!=6||c==Case::ContainMaskHit||x<9)m.set(x,y);s.mask=std::make_shared<const BinaryMask>(m);}return s;
}
// Fixed actual public profile: no generalized fixture options are promised.
inline Bytes source(int depth,unsigned alias=0x21110001u){Options o;o.retained=true;o.carried=true;return source_variant(depth,alias,Case::ContainRectHit,o);}
inline Bytes want(int depth,unsigned alias=0x21110001u){Options o;o.retained=true;o.carried=true;return want_variant(depth,alias,Case::ContainRectHit,o);}
inline RegionSelection selection(){RegionSelection s;s.state=SelectionLayerState::Mask;s.carrier_size={16,16};s.bounds={0,0,16,16};BinaryMask m(16,16);for(int y=0;y<16;++y)for(int x=0;x<16;++x)if((x!=5&&x!=7)||y!=6)m.set(x,y);s.mask=std::make_shared<const BinaryMask>(m);return s;}
constexpr std::array<int,12> expected_wire_h{7,-1,7,7,1,0,1,1,2,1,0,0};
// before=31 live records; one retained split adds V/SC/MC+2CP, keeps LC0.
// Physical Region membership order after split:6+,7+,5+,5-,7-,6-.
// The kept original LC0 contains only MC7 selector1, saved box81,88,119,105.

}
