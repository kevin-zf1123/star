#pragma once
// Read-only research oracle. No command/mutation kernel creates these expected
// fields. Not a native-runtime golden; parent validates once new APIs exist.
#include "vector_document_geometry_fixture.hpp"

namespace retas_cli_paint_edit_fixture {
using namespace retas;
using namespace retas_test;
enum class Layout { FourRectangles, EmptyExterior, FourOutlinedRectangles };
constexpr std::uint64_t incoming=0x4567abcd23451234ull;
constexpr std::array<Rect,4> rectangles{{{2,2,4,4},{10,2,4,4},{2,10,4,4},{10,10,4,4}}};
inline Bytes common(int width,int height,int depth,double dpi,bool marker){
    Writer w;w.i32(width);w.i32(height);w.i32(depth);w.f64(dpi);w.string("edit literal");
    for(int n:{0,1,1,marker?1:0,0})w.i32(n);w.u64(0);w.i32(0);w.i32(0);
    for(int n=0;n<2;++n){w.f64(0);w.i32(-1);w.f64(0);}w.i32(100);w.i32(1);w.i32(1);w.u8(0x91);return w.data;
}
inline Bytes file(int depth,std::uint32_t family,const Bytes& owner,const Bytes& plane){
    Writer b;const auto length=[&](double n){b.f64(n);b.i32(0);b.f64(144);};
    length(16);length(16);b.i32(0);for(int n=2;n<14;++n)length(n);b.f64(100);length(16);length(16);b.f64(144);b.f64(144);b.i32(0);b.u8(0x92);
    Writer child;child.section(common(0,0,0,2304,true));child.section(plane);child.u8(0x93);
    Writer planes;planes.i32(1);planes.i32(0);planes.u32(0x22100001);planes.section(child.data);planes.u8(0x94);
    Writer layer;layer.section(common(16,16,depth,144,true));layer.section(owner);layer.section(planes.data);layer.u8(0x95);
    Writer layers;layers.i32(1);layers.i32(0);layers.u32(family);layers.section(layer.data);layers.u8(0x96);
    Writer out;out.raw(ascii("CCEL"));out.u16(0x100);out.section(Bytes{0xca,0xfe});out.section(b.data);out.section(layers.data);out.u8(0x97);return out.data;
}
inline Bytes gradient(){
    Writer w;w.u32(0x55aa0001);vector_refs(w,{0,1});vector_refs(w,{1,2});
    for(int n:{0,0,256,0})w.i32(n);w.u32(0x7fc12345);w.u8(0xe3);return w.data;
}
inline Bytes texture(int depth){
    // Independent embedded-image wire helper, then only its fixture backlink
    // is framed anew; no command under investigation is invoked.
    auto t=decode_vector_texture(vector_texture_leaf(depth));t.faces={3};return encode_vector_texture(t);
}
inline Bytes source(int depth=64,std::uint32_t family=0x21200000,Layout layout=Layout::FourRectangles,bool marked=true){
    const bool empty=layout==Layout::EmptyExterior;
    VectorWirePools base,face;
    const auto loop=[&](int model,int selector,int region,VectorBounds box,bool populated){
        Writer w;w.i32(populated?1:0);if(populated){w.i32(model);w.i32(selector);}w.i32(region);
        for(int n:{box.left,box.top,box.right,box.bottom})w.i32(n);w.u8(0xa4);return w.data;
    };
    if(!empty)for(int i=0;i<4;++i){
        const auto r=rectangles[std::size_t(i)];const int x=r.x*16,y=r.y*16,z=(r.x+r.width)*16,b=(r.y+r.height)*16;
        const std::array<std::array<int,2>,4> points{{{x,y},{z,y},{z,b},{x,b}}};
        for(int j=0;j<4;++j){const int id=4*i+j,prev=4*i+(j+3)%4,next=4*i+(j+1)%4;Writer v;v.i32(points[j][0]);v.i32(points[j][1]);vector_refs(v,{id,prev});v.u8(0xa1);base[0].push_back({id,v.data});
            Writer s;s.i32(id);s.i32(next);s.i32((points[j][0]+points[(j+1)%4][0])/2);s.i32((points[j][1]+points[(j+1)%4][1])/2);s.i32(i);vector_refs(s,{});s.u8(0xa2);base[2].push_back({id,s.data});}
        const VectorBounds box{x,y,z+1,b+1};Writer m;m.i32(4);for(int j=0;j<4;++j)m.i32(4*i+j);m.u32(layout==Layout::FourOutlinedRectangles?0x43u:3u);m.i32(-1);m.i32(0);m.i32(i);m.i32(1);m.i32(i);
        for(int n:{x,y,z+1,b+1,0,0,0,0})m.i32(n);m.i32(-1);m.i32(-1);m.u8(0xa3);base[3].push_back({i,m.data});
        face[0].push_back({i,loop(i,0,4,box,true)});Writer region;region.section(loop(i,1,i,box,true));vector_refs(region,{});region.i32(1);region.i32(i);region.u8(0xa5);face[1].push_back({i,region.data});
    }
    Writer exterior;exterior.section(loop(0,0,empty?0:4,{},false));if(empty)vector_refs(exterior,{});else vector_refs(exterior,{0,1,2,3});if(empty)vector_refs(exterior,{0,1,2,3});else vector_refs(exterior,{});exterior.u8(0xa5);face[1].push_back({empty?0:4,exterior.data});
    const std::array<std::uint32_t,4> kinds{1,2,2,4};
    for(int i=0;i<4;++i){Writer f;f.i32(empty?0:i);const bool flag=marked&&(!empty||i<2);f.u32((0xa0000000u+std::uint32_t(i)*0x10000000u)|(flag?0x10000u:0u)|kinds[i]);
        if(i==0)f.u64(0x1234333322221111ull);else f.i32(0);f.u8(0xa6);face[2].push_back({i,f.data});}
    const auto nodes=vector_material_nodes();for(int i=0;i<2;++i)face[3].push_back({i,nodes[std::size_t(i)]});face[4].push_back({0,gradient()});face[5].push_back({0,texture(depth)});
    Writer bh,fh;for(int n:empty?std::array<int,6>{-1,-1,-1,-1,-1,-1}:std::array<int,6>{15,-1,15,3,-1,-1})bh.i32(n);
    for(int n:empty?std::array<int,6>{-1,0,3,1,0,0}:std::array<int,6>{3,4,3,1,0,0})fh.i32(n);bh.u8(0xa7);fh.u8(0xa8);
    Writer core;core.section(bh.data);core.section(fh.data);core.section(vector_pools(base));core.section(vector_pools(face));core.u8(0xa9);
    Writer top,bs,border;top.i32(empty?0:16);if(!empty)for(int i=0;i<16;++i)top.i32(i);top.i32(empty?0:4);if(!empty)for(int i=0;i<4;++i)top.i32(i);top.u8(0xba);
    bs.section(top.data);bs.i32(empty?1:5);for(int i=0;i<(empty?1:5);++i)bs.i32(i);bs.u8(0xbb);border.section(common(0,0,0,2304,false));border.section(bs.data);border.u8(0xbc);
    Writer owner;owner.section(core.data);owner.section(border.data);owner.u8(0xbd);Writer ps;vector_refs(ps,{0,1,2,3});vector_refs(ps,{0});vector_refs(ps,{0});ps.u8(0xbe);
    return file(depth,family,owner.data,ps.data);
}
inline DocumentData expected_color(const Bytes& input,bool change_gray,std::uint64_t color=incoming){
    auto d=decode_cel(input);auto a=decode_vector_paint_archive(d.layers[0]);const auto forced=color|0xffff000000000000ull;
    // Input to these positive cases has every Face marked, or caller force1.
    for(auto& r:a.faces){const auto old=r.value;const auto value=change_gray&&((old.flags&15)==1)?((forced&0x0000ffffffffffffull)|(old.color&0xffff000000000000ull)):change_gray?forced:color;
        r.value.flags=(old.flags&0xfffffff1u)|1;r.value.color=value;r.value.material=-1;}
    a.gradnodes.clear();a.gradations.clear();a.textures.clear();a.face_high_water[3]=1;a.face_high_water[4]=a.face_high_water[5]=-1;
    d.layers[0].runtime_vector_high_water[9]=1;d.layers[0].runtime_vector_high_water[10]=-1;d.layers[0].runtime_vector_high_water[11]=-1;
    Writer ps;vector_refs(ps,{0,1,2,3});vector_refs(ps,{});vector_refs(ps,{});ps.u8(0xbe);d.layers[0].planes[0].specific=ps.data;d.layers[0].specific=encode_vector_paint_archive(a);return d;
}
inline DocumentData expected_clear(const Bytes& input){
    auto d=decode_cel(input);auto a=decode_vector_paint_archive(d.layers[0]);
    // Valid for EmptyExterior or FourOutlinedRectangles:5BE4F0 performs no
    // boundary dissolve. Faces release0,1,2,3 in native Region order. Native
    // cursor drops to0 on first release, leaving H3 after all records retire.
    a.faces.clear();a.gradnodes.clear();a.gradations.clear();a.textures.clear();for(auto& r:a.regions)r.value.faces.clear();a.face_high_water[2]=3;a.face_high_water[3]=1;a.face_high_water[4]=a.face_high_water[5]=-1;
    d.layers[0].runtime_vector_high_water[8]=3;d.layers[0].runtime_vector_high_water[9]=1;d.layers[0].runtime_vector_high_water[10]=-1;d.layers[0].runtime_vector_high_water[11]=-1;
    Writer ps;for(int i=0;i<3;++i)ps.i32(0);ps.u8(0xbe);d.layers[0].planes[0].specific=ps.data;d.layers[0].specific=encode_vector_paint_archive(a);return d;
}
inline std::vector<Pixel> expected_rgba(int depth,bool change_gray,bool clear=false,std::uint64_t color=incoming){
    std::vector<Pixel> out(16*16);if(clear)return out;
    for(std::size_t i=0;i<rectangles.size();++i){auto p=Pixel{std::uint16_t(color),std::uint16_t(color>>16),std::uint16_t(color>>32),std::uint16_t(color>>48)};
        if(change_gray)p.a=i==0?0x1234:0xffff;if(depth==32)p=Pixel::rgba8(p.r>>8,p.g>>8,p.b>>8,p.a>>8);
        const auto r=rectangles[i];for(int y=r.y;y<r.y+r.height;++y)for(int x=r.x;x<r.x+r.width;++x)out[std::size_t(y)*16+x]=p;}
    return out;
}
inline DocumentData blank(int depth){auto d=make_document(4,4,depth);auto& l=d.layers[0];l.family=0x21200000;l.current_plane=0;VectorPaintArchive a;a.base.high_water.fill(-1);a.face_high_water.fill(-1);a.border.common=l.common;a.border.common.resolution*=16;a.border.common.width=a.border.common.height=a.border.common.depth=0;a.regions={{0,{{{},0,{},{}},{},{}},{0xc1}}};a.border.regions={0};a.face_high_water[1]=0;l.specific=encode_vector_paint_archive(a);Plane p;p.family=0x22100001;p.common=a.border.common;Writer w;for(int i=0;i<3;++i)w.i32(0);w.u8(0xc4);p.specific=w.data;l.planes={p};return d;}
inline DocumentData selected_expected(DocumentData d,int side,bool gray){auto& l=d.layers[0];auto a=decode_vector_paint_archive(l);const int n=side*16;const std::array<std::array<int,2>,4> v{{{0,0},{n,0},{n,n},{0,n}}};for(int i=0;i<4;++i){const int next=(i+1)%4;const std::vector<int> incident=i?std::vector<int>{i-1,i}:std::vector<int>{0,3};a.base.vertices.push_back({i,{v[i][0],v[i][1],incident},{}});a.base.subcurves.push_back({i,{i,next,(v[i][0]+v[next][0])/2,(v[i][1]+v[next][1])/2,i,{}},{}});VectorModelCurve m;m.flags=3;m.line=-1;m.subcurves={i};m.target_kinds={0,1};m.targets={0,2};m.crosspoints={-1,-1};m.scalars={std::min(v[i][0],v[next][0]),std::min(v[i][1],v[next][1]),std::max(v[i][0],v[next][0])+1,std::max(v[i][1],v[next][1])+1,0,0,0,0};a.base.models.push_back({i,m,{}});}a.base.high_water={3,-1,3,3,-1,-1};a.face_high_water={0,2,gray?-1:0,-1,-1,-1};a.border.vertices={0,1,2,3};a.border.models={0,1,2,3};a.border.regions={0,2};a.regions[0].value.holes={0};a.regions.push_back({2,{{{{0,1},{1,1},{2,1},{3,1}},2,{0,0,n+1,n+1},{}},{},gray?std::vector<int>{}:std::vector<int>{0}},{}});a.loops={{0,{{{3,0},{2,0},{1,0},{0,0}},0,{0,0,n+1,n+1},{}},{}}};if(!gray)a.faces={{0,{2,1,incoming,-1},{}}};Writer w;w.i32(gray?0:1);if(!gray)w.i32(0);w.i32(0);w.i32(0);w.u8(0xc4);l.planes[0].specific=w.data;
 //whole1 on blank ink compares equal empty Face lists across every MC.
 //5BE4F0 therefore dissolves the rectangle into exterior0. Ascending
 //V/SC/MC releases retain H3; Loop0 drops H to-1, Region2 leaves H2
 //because exterior1 already lowered its free cursor to1.
 if(gray){a.base.vertices.clear();a.base.subcurves.clear();a.base.models.clear();a.loops.clear();a.regions.resize(1);a.regions[0].value.holes.clear();a.border.vertices.clear();a.border.models.clear();a.border.regions={0};a.face_high_water[0]=-1;}
 l.specific=encode_vector_paint_archive(a);return d;}
inline DocumentData erase_source(int depth=32,unsigned alias=0x22100001){auto d=make_document(16,16,depth,144);auto& o=d.layers[0];o.family=0x21200000;o.suffix={0xa1};o.plane_suffix={0xa2};VectorPaintArchive a;a.base.high_water.fill(-1);a.face_high_water.fill(-1);a.border.common=o.common;a.border.common.width=a.border.common.height=a.border.common.depth=0;a.border.common.resolution*=16;a.border.common.suffix={0xb1};a.border.record_suffix={0xb2};a.border.topology_suffix={0xb3};a.border.specific_suffix={0xb4};
    const std::array<VectorFaceVertex,4> points{{{32,32},{96,32},{96,96},{32,96}}};for(int i=0;i<4;++i){const int z=(i+1)%4;a.base.vertices.push_back({i,{points[i].x,points[i].y,{i,(i+3)%4}},{0xc1}});a.base.subcurves.push_back({i,{i,z,(points[i].x+points[z].x)/2,(points[i].y+points[z].y)/2,0,{}},{0xc2}});}VectorModelCurve m;m.flags=0x43;m.line=-1;m.subcurves={0,1,2,3};m.target_kinds={0,1};m.targets={0,0};m.crosspoints={-1,-1};m.scalars={32,32,97,97,0,0,0,0};a.base.models={{0,m,{0xc3}}};a.base.high_water={3,-1,3,0,-1,-1};
    a.loops={{0,{{{0,0}},1,{32,32,97,97},{0xd1}},{0xd2}}};a.regions={{0,{{{{0,1}},0,{32,32,97,97},{0xd3}},{},{0}},{0xd4}},{1,{{{},1,{},{0xd5}},{0},{}},{0xd6}}};a.faces={{0,{0,1,0xffff00000000ffffull,-1},{0xd7}}};a.face_high_water={0,1,0,-1,-1,-1};a.border.vertices={0,1,2,3};a.border.models={0};a.border.regions={0,1};o.specific=encode_vector_paint_archive(a);Plane p;p.family=alias;p.common=a.border.common;Writer w;vector_refs(w,{0});vector_refs(w,{});vector_refs(w,{});w.u8(0xe1);p.specific=w.data;p.suffix={0xe2};o.planes={p};o.current_plane=0;return d;}
inline DocumentData erase_expected(const DocumentData& source){auto d=source;auto a=decode_vector_paint_archive(d.layers[0]);a.faces.clear();a.regions[0].value.faces.clear();a.face_high_water[2]=-1;d.layers[0].runtime_vector_high_water[8]=-1;d.layers[0].specific=encode_vector_paint_archive(a);Writer w;vector_refs(w,{});vector_refs(w,{});vector_refs(w,{});w.u8(0xe1);d.layers[0].planes[0].specific=w.data;return d;}
}
