#pragma once
#include "retas/document.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/vector_extension_archive.hpp"
#include <array>
#include <algorithm>
#include <zlib.h>

namespace retas_test {
using namespace retas;
using VectorWirePools=std::array<std::vector<std::pair<int,Bytes>>,6>;
inline void vector_refs(Writer& w,std::initializer_list<int> values){w.i32(int(values.size()));for(auto v:values)w.i32(v);}
inline void mask_sample(Raster& r,int x,int y,unsigned value){
    auto& tile=r.tiles[{x/256,y/256}];if(!tile)tile=std::make_shared<Bytes>(r.tile_bytes(),0);else if(tile.use_count()!=1)tile=std::make_shared<Bytes>(*tile);
    const auto index=std::size_t(y%256)*256+x%256;
    if(r.depth==1){const auto bit=unsigned(0x80u>>(index%8));(*tile)[index/8]=std::uint8_t(((*tile)[index/8]&~bit)|(value?bit:0));}
    else (*tile)[index]=std::uint8_t(value);
}
inline DocumentData scaled_bitmap_document(int scale,int width,int height,int document_width=64,int document_height=32){
    auto data=make_document(document_width,document_height,1);auto& p=data.layers[0].planes[0];
    p.common.width=width;p.common.height=height;p.common.resolution=data.base.dpi*scale;
    p.raster.emplace(width,height,1,p.common.resolution);return data;
}
inline void bitmap_cell(Raster& r,int scale,int x,int y,unsigned count){
    for(unsigned bit=0;bit<count;++bit)mask_sample(r,scale*x+int(bit)%scale,scale*y+int(bit)/scale,1);
}
inline void rgb24_sample(Raster& r,int x,int y,Pixel color,unsigned next_byte){
    auto& tile=r.tiles[{x/256,y/256}];if(!tile)tile=std::make_shared<Bytes>(r.tile_bytes(),0);else if(tile.use_count()!=1)tile=std::make_shared<Bytes>(*tile);
    const auto at=(std::size_t(y%256)*256+x%256)*3;(*tile)[at]=std::uint8_t(color.b/257);(*tile)[at+1]=std::uint8_t(color.g/257);(*tile)[at+2]=std::uint8_t(color.r/257);
    // The final physical sample deliberately leaves lookahead unowned.
    if(at+3<tile->size())(*tile)[at+3]=std::uint8_t(next_byte);
}
inline Bytes vector_pools(const VectorWirePools& pools){Writer out;for(const auto& records:pools){Writer p;for(const auto& [id,b]:records){p.i32(id);p.section(b);}out.section(p.data);}return out.data;}
inline Bytes vector_common(int w,int h,int depth,double dpi,int x=0,int y=0,std::uint64_t color=0){
    Writer out;out.i32(w);out.i32(h);out.i32(depth);out.f64(dpi);out.string("vector literal");
    for(int v:{0,1,1,0,0})out.i32(v);out.u64(color);out.i32(x);out.i32(y);
    for(int i=0;i<2;++i){out.f64(0);out.i32(-1);out.f64(0);}out.i32(100);out.i32(1);out.i32(1);out.u8(0x91);return out.data;
}
inline Bytes vector_file(int w,int h,int depth,std::uint32_t root,std::uint32_t plane,const Bytes& owner,const Bytes& plane_specific,int x=0,int y=0,std::uint64_t plane_color=0){
    Writer base;const auto length=[&](double v){base.f64(v);base.i32(0);base.f64(144);};
    length(w);length(h);base.i32(0);for(int i=2;i<14;++i)length(i);base.f64(100);length(w);length(h);base.f64(144);base.f64(144);base.i32(0);base.u8(0x92);
    Writer p;p.section(vector_common(0,0,0,2304,0,0,plane_color));p.section(plane_specific);p.u8(0x93);
    Writer planes;planes.i32(1);planes.i32(0);planes.u32(plane);planes.section(p.data);planes.u8(0x94);
    Writer layer;layer.section(vector_common(w,h,depth,144,x,y));layer.section(owner);layer.section(planes.data);layer.u8(0x95);
    Writer layers;layers.i32(1);layers.i32(0);layers.u32(root);layers.section(layer.data);layers.u8(0x96);
    Writer out;out.raw(ascii("CCEL"));out.u16(0x100);out.section(Bytes{0xca,0xfe});out.section(base.data);out.section(layers.data);out.u8(0x97);return out.data;
}
// Independent positional fields; the production typed encoder does not create
// these source records, metadata, cached bounds or topology-list suffixes.
inline Bytes vector_line_fixture(int depth=32,std::uint32_t root=0x22100000,std::uint32_t plane=0x21210001,int x=0,int y=0,int w=32,int h=24){
    VectorWirePools pools;
    for(int id:{0,1}){Writer v;v.i32(id?384:128);v.i32(128);vector_refs(v,{0});v.u8(0xa1+id);pools[0].push_back({id,v.data});}
    Writer sub;sub.i32(0);sub.i32(1);sub.i32(128);sub.i32(128);sub.i32(0);vector_refs(sub,{});sub.u8(0xb1);pools[2].push_back({0,sub.data});
    Writer model;vector_refs(model,{0});model.u32(3);model.i32(0);for(int i=0;i<2;++i){model.i32(0);model.i32(-1);}
    for(int value:{128,128,385,129,112,112,401,145})model.i32(value);model.i32(-1);model.i32(-1);model.u8(0xb2);pools[3].push_back({0,model.data});
    Writer line;line.i32(1);line.i32(0);line.i32(1);line.u32(0x41800000);line.u64(0xffffffff00000000ull);for(int value:{112,112,401,145})line.i32(value);line.u8(0xb3);pools[5].push_back({0,line.data});
    Writer header;for(int value:{1,-1,0,0,-1,0})header.i32(value);header.u8(0xb4);Writer body;body.raw(vector_pools(pools));body.u8(0xb5);Writer owner;owner.section(header.data);owner.section(body.data);owner.u8(0xb6);
    Writer specific;
    if(plane==0x21210001||plane==0x21220001){Writer topology,lines;vector_refs(topology,{0,1});vector_refs(topology,{0});topology.u8(0xa1);vector_refs(lines,{0});lines.u8(0xb2);specific.section(topology.data);specific.section(lines.data);specific.u8(0xc3);}
    else{vector_refs(specific,{0});specific.u8(0xc3);}
    return vector_file(w,h,depth,root,plane,owner.data,specific.data,x,y);
}
inline DocumentData vector_joined_width_fixture(int depth=32,std::uint32_t root=0x22100000){
    auto source=decode_cel(vector_line_fixture(depth,root,0x21120001));auto a=decode_vector_line_archive(source.layers[0]);a.vertices[0].value={256,256,{0,1}};a.vertices[1].value={384,256,{0}};a.vertices.push_back({2,{256,128,{1}},{0xe1}});a.subcurves[0].value.control_x=272;a.subcurves[0].value.control_y=256;a.subcurves.push_back({1,{0,2,256,192,1,{}},{0xe2}});a.models[0].value.flags=7;a.models[0].value.scalars={256,256,385,257,200,200,450,350};auto m=a.models[0];m.index=1;m.value.subcurves={1};m.value.line=1;m.value.scalars={1000,1000,1100,1100,1000,1000,1100,1100};a.models.push_back(m);a.lines[0].value.half_width_bits=0x40820000;a.lines[0].value.archived_bounds={200,200,450,350};auto l=a.lines[0];l.index=1;l.value.members={{1,1}};l.value.half_width_bits=0x41010000;l.value.archived_bounds={1000,1000,1100,1100};a.lines.push_back(l);a.high_water[0]=2;a.high_water[2]=a.high_water[3]=a.high_water[5]=1;a.high_water[4]=99;source.layers[0].specific=encode_vector_line_archive(a);Writer refs;vector_refs(refs,{0,1});refs.u8(0xc3);source.layers[0].planes[0].specific=refs.data;return source;
}
// An unpainted exterior Region 0, with no vertices, faces or materials.
// Encode the positional wire fields independently of the archive writer.
inline Bytes empty_paint_cel() {
    Writer base_header, face_header, outer, region, graph, topology, refs, border, owner, plane;
    for (int i = 0; i < 6; ++i)
        base_header.i32(-1);
    for (int value : {-1, 0, -1, -1, -1, -1})
        face_header.i32(value);
    outer.i32(0);
    outer.i32(0);
    for (int i = 0; i < 4; ++i)
        outer.i32(0);
    region.section(outer.data);
    vector_refs(region, {});
    vector_refs(region, {});
    VectorWirePools parts;
    parts[1].push_back({0, region.data});
    graph.section(base_header.data);
    graph.section(face_header.data);
    graph.section(vector_pools({}));
    graph.section(vector_pools(parts));
    vector_refs(topology, {});
    vector_refs(topology, {});
    refs.section(topology.data);
    vector_refs(refs, {0});
    border.section(vector_common(0, 0, 0, 2304));
    border.section(refs.data);
    owner.section(graph.data);
    owner.section(border.data);
    for (int i = 0; i < 3; ++i)
        vector_refs(plane, {});
    return vector_file(2340, 1654, 32, 0x21200000, 0x22100001, owner.data, plane.data);
}
inline Bytes vector_paint_fixture(int depth=32,std::uint32_t root=0x21200000,int x=0,int y=0,unsigned material=1,const Bytes& leaf={},const std::vector<Bytes>& nodes={}){
    VectorWirePools base,face;
    constexpr std::array<std::array<int,2>,4> coords{{{128,128},{384,128},{384,384},{128,384}}};
    for(int id=0;id<4;++id){Writer v;v.i32(coords[id][0]);v.i32(coords[id][1]);vector_refs(v,{id,(id+3)%4});v.u8(0xa1);base[0].push_back({id,v.data});
        Writer s;s.i32(id);s.i32((id+1)%4);s.i32(5);s.i32(7);s.i32(0);vector_refs(s,{});s.u8(0xa2);base[2].push_back({id,s.data});}
    Writer m;vector_refs(m,{0,1,2,3});m.u32(3);m.i32(-1);m.i32(0);m.i32(0);m.i32(1);m.i32(0);for(int v:{128,128,385,385,0,0,0,0})m.i32(v);m.i32(-1);m.i32(-1);m.u8(0xa3);base[3].push_back({0,m.data});
    const auto loop=[](int selector,int region){Writer w;w.i32(1);w.i32(0);w.i32(selector);w.i32(region);for(int v:{128,128,385,385})w.i32(v);w.u8(0xa4);return w.data;};
    face[0].push_back({0,loop(0,-1)});Writer region;region.section(loop(1,0));vector_refs(region,{});vector_refs(region,{0});region.u8(0xa5);face[1].push_back({0,region.data});
    Writer f;f.i32(0);f.u32(0x12340000|material);if(material==1)f.u64(0xffff00000000ffffull);else if(material==2||material==4)f.i32(0);f.u8(0xa6);face[2].push_back({0,f.data});
    // Malformed inactive gradnode is retained; only material pools are visited
    // by geometry. An orphan node alone does not prohibit solid Resolution.
    if(nodes.empty())face[3].push_back({0,Bytes{0xde,0xad}});else for(std::size_t i=0;i<nodes.size();++i)face[3].push_back({int(i),nodes[i]});
    if(material==2)face[4].push_back({0,leaf});if(material==4)face[5].push_back({0,leaf});
    Writer bh,fh;for(int v:{3,-1,3,0,-1,-1})bh.i32(v);for(int v:{0,0,0,nodes.empty()?0:int(nodes.size())-1,material==2?0:-1,material==4?0:-1})fh.i32(v);bh.u8(0xa7);fh.u8(0xa8);
    Writer core;core.section(bh.data);core.section(fh.data);core.section(vector_pools(base));core.section(vector_pools(face));core.u8(0xa9);
    Writer border,bs,topology;vector_refs(topology,{0});vector_refs(topology,{0});topology.u8(0xba);bs.section(topology.data);vector_refs(bs,{0});bs.u8(0xbb);
    border.section(vector_common(0,0,0,2304));border.section(bs.data);border.u8(0xbc);
    Writer owner;owner.section(core.data);owner.section(border.data);owner.u8(0xbd);Writer ps;vector_refs(ps,{0});vector_refs(ps,material==2?std::initializer_list<int>{0}:std::initializer_list<int>{});vector_refs(ps,material==4?std::initializer_list<int>{0}:std::initializer_list<int>{});ps.u8(0xbe);
    return vector_file(32,24,depth,root,0x22100001,owner.data,ps.data,x,y);
}
inline std::vector<Bytes> vector_material_nodes(){std::vector<Bytes> nodes;for(int i:{0,1}){Writer w;w.u16(0);w.u16(0);w.u16(65535);w.u16(65535);w.u32(i?0x3f800000:0);w.u8(0xe1+i);nodes.push_back(w.data);}return nodes;}
inline Bytes vector_gradient_leaf(bool radial=false){Writer w;w.u32(0x55aa0000|(radial?2:1));vector_refs(w,{0,1});vector_refs(w,{-17,0,0});for(int v:{0,0,radial?3:4,radial?4:3})w.i32(v);w.u32(radial?0x3f000000:0x7fc12345);w.u8(0xe3);return w.data;}
inline DocumentData vector_paint_line_fixture(int depth=32,std::uint32_t root=0x21200000,std::uint32_t alias=0x21120001){
    // Preserve an independently framed Face/Border graph and add a disjoint
    // independently framed open Line; no width-edit code creates the input.
    auto d=decode_cel(vector_paint_fixture(depth,root));auto a=decode_vector_paint_archive(d.layers[0]);const auto seed=decode_cel(vector_line_fixture(depth,0x22100000,alias));auto line=decode_vector_line_archive(seed.layers[0]);
    for(auto r:line.vertices){r.index+=4;for(auto& id:r.value.subcurves)id+=4;a.base.vertices.push_back(r);}for(auto r:line.subcurves){r.index+=4;r.value.vertex_a+=4;r.value.vertex_b+=4;r.value.model+=1;a.base.subcurves.push_back(r);}for(auto r:line.models){r.index+=1;for(auto& id:r.value.subcurves)id+=4;a.base.models.push_back(r);}a.base.lines=line.lines;for(auto& r:a.base.lines)for(auto& member:r.value.members)member.model+=1;a.base.high_water[0]=5;a.base.high_water[2]=4;a.base.high_water[3]=1;a.base.high_water[5]=0;d.layers[0].specific=encode_vector_paint_archive(a);
    auto plane=seed.layers[0].planes[0];if(alias==0x21210001||alias==0x21220001){Writer topology,lines,specific;vector_refs(topology,{4,5});vector_refs(topology,{1});topology.u8(0xa1);vector_refs(lines,{0});lines.u8(0xb2);specific.section(topology.data);specific.section(lines.data);specific.u8(0xc3);plane.specific=specific.data;}d.layers[0].planes.push_back(plane);d.layers[0].current_plane=1;return d;
}
inline Bytes vector_texture_leaf(int depth=32){
    Writer header,extent,blocks,image,framed,leaf;header.u16(0x100);header.u32(1);header.u32(1);header.u32(depth);header.f64(72);header.u32(1);header.u8(3);header.u8(0xf1);
    for(int v:{0,0,1,1})extent.i32(v);extent.u8(0);extent.u8(0xf2);Bytes pixels(std::size_t(256*256*depth/8),0);
    if(depth==32){pixels[0]=255;pixels[3]=255;}else {pixels[0]=pixels[1]=pixels[6]=pixels[7]=255;}pixels[10000]=0xab;
    blocks.u8(1);blocks.u32(std::uint32_t(pixels.size()));blocks.raw(pixels);blocks.u8(0xf3);image.section(header.data);image.section(extent.data);image.section(blocks.data);image.u8(0xf4);framed.section(image.data);leaf.raw(framed.data);
    leaf.string(Bytes{0x81,0x40,0,0x0d,0xfe});leaf.u32(0x55aa0001);vector_refs(leaf,{-17,0,0});leaf.i32(128);leaf.i32(128);leaf.u32(0x41800000);leaf.u32(0x41800000);leaf.u32(0);leaf.u32(0);leaf.u8(0xf5);return leaf.data;
}
inline Bytes vector_extension_fixture(bool shape=false,int depth=32,int x=0,int y=0){
    // Primitive wire framing authors extension input, without typed encoders.
    const auto seed=decode_cel(shape?vector_paint_fixture(depth):vector_line_fixture(depth));
    Reader outer(seed.layers[0].specific);Writer owner,eh,eb,pool,ps;
    eh.i32(0x7fffffff);eh.u8(0xe3);
    for(int id:{64,2}){Writer leaf;leaf.i32(shape?-17:0);if(shape)leaf.i32(0);leaf.u32(0xa5f10001);leaf.i32(-3);leaf.i32(5);leaf.i32(7);leaf.i32(-9);leaf.u32(id==64?0x41f00000:0x44340000);leaf.i32(101);if(!shape){leaf.i32(11);leaf.i32(-13);}leaf.u8(id==64?0xe1:0xe2);pool.i32(id);pool.section(leaf.data);}
    eb.section(pool.data);eb.u8(0xe4);
    if(shape){auto c=outer.section();auto bh=c.section(),fh=c.section(),bb=c.section(),fb=c.section();Writer core;
        core.section(bh.take(bh.remaining()));core.section(fh.take(fh.remaining()));core.section(eh.data);core.section(bb.take(bb.remaining()));core.section(fb.take(fb.remaining()));core.section(eb.data);core.raw(c.take(c.remaining()));owner.section(core.data);owner.raw(outer.take(outer.remaining()));
        Writer border,topology,lines,paint;vector_refs(topology,{});vector_refs(topology,{});topology.u8(0xd1);border.section(topology.data);vector_refs(border,{});border.u8(0xd2);ps.section(border.data);vector_refs(lines,{});lines.u8(0xd3);ps.section(lines.data);vector_refs(paint,{0});vector_refs(paint,{});vector_refs(paint,{});paint.u8(0xd4);ps.section(paint.data);
    }else{auto bh=outer.section(),bb=outer.section();owner.section(bh.take(bh.remaining()));owner.section(eh.data);owner.section(bb.take(bb.remaining()));owner.section(eb.data);owner.raw(outer.take(outer.remaining()));Writer bundle;bundle.raw(seed.layers[0].planes[0].specific);ps.section(bundle.data);}
    vector_refs(ps,{64});ps.u8(0xd5);
    return vector_file(32,24,depth,shape?0x40002000:0x40004000,shape?0x40000002:0x40000001,owner.data,ps.data,x,y);
}
inline Bytes vector_ruler_render_fixture(int depth=32){
    const auto seed=decode_cel(vector_line_fixture(depth));Reader r(seed.layers[0].specific);auto bh=r.section(),bb=r.section();Writer owner,eh,eb,pool;
    eh.i32(66);eh.u8(0xe3);
    for(int id:{64,65,66}){Writer leaf;const bool circle=id!=65;leaf.i32(circle?-17:0);leaf.u32(circle?4:0);leaf.i32(circle?(id==64?512:768):0);leaf.i32(circle?256:0);leaf.i32(circle?64:0);leaf.i32(circle?std::numeric_limits<int>::min():0);leaf.u32(circle?0x7fc12345:0);for(int i=0;i<3;++i)leaf.i32(0);leaf.u8(0xc1+id-64);pool.i32(id);pool.section(leaf.data);}
    eb.section(pool.data);eb.u8(0xe4);owner.section(bh.take(bh.remaining()));owner.section(eh.data);owner.section(bb.take(bb.remaining()));owner.section(eb.data);owner.raw(r.take(r.remaining()));
    Writer ps,bundle;bundle.raw(seed.layers[0].planes[0].specific);ps.section(bundle.data);vector_refs(ps,{64,65,66});ps.u8(0xee);
    return vector_file(64,32,depth,0x40004000,0x40000001,owner.data,ps.data,0,0,0xffff00000000ffffull);
}
inline retas::DocumentData vector_shape_selection_fixture(){
    auto d=retas::decode_cel(retas_test::vector_extension_fixture(true));auto a=retas::decode_vector_shape_archive(d.layers[0]);a.shapes.resize(1);a.shapes[0].value.flags=0x10001;a.paint.border.vertices.clear();a.paint.border.models.clear();a.paint.border.regions.clear();a.paint.loops.clear();a.paint.face_high_water[0]=-1;a.paint.base.models[0].value.targets[0]=-1;
    d.layers[0].specific=retas::encode_vector_shape_archive(a);retas::Writer top,b,line,paint,w;retas_test::vector_refs(top,{0,1,2,3});retas_test::vector_refs(top,{0});b.section(top.data);retas_test::vector_refs(b,{0});w.section(b.data);retas_test::vector_refs(line,{});w.section(line.data);retas_test::vector_refs(paint,{0});retas_test::vector_refs(paint,{});retas_test::vector_refs(paint,{});w.section(paint.data);retas_test::vector_refs(w,{64});d.layers[0].planes[0].specific=w.data;d.layers[0].planes[0].common.flags[3]=1;return d;
}
inline Bytes vector_ruler_profile_fixture(int depth=32,unsigned kind=2,bool variable=false,bool closed=false,bool quadratic=false,std::uint32_t retained=0x30){
    const auto seed=decode_cel(vector_ruler_render_fixture(depth));Reader outer(seed.layers[0].specific);auto bh=outer.section(),eh=outer.section(),bb=outer.section(),eb=outer.section();VectorWirePools pools;
    const std::array<std::array<int,2>,4> xy{{{128,128},{384,128},{384,384},{128,384}}};const int count=closed?4:1;int node_id=0;
    for(int i=0;i<(closed?4:2);++i){Writer v;v.i32(xy[i][0]);v.i32(xy[i][1]);if(closed)vector_refs(v,{i,(i+3)%4});else vector_refs(v,{0});v.u8(0xa1);pools[0].push_back({i,v.data});}
    const std::array<std::uint32_t,5> scales{0x3f000000,0x3f800000,0x40000000,0x3f800000,0x3f000000},parameters{0x7fc12345,0x3e800000,0x3f000000,0x3f400000,0xffc54321};
    for(int i=0;i<count;++i){const int next=closed?(i+1)%4:1;Writer s;s.i32(i);s.i32(next);s.i32((xy[i][0]+xy[next][0])/2);s.i32((xy[i][1]+xy[next][1])/2);s.i32(0);s.i32(variable?5:0);if(variable)for(int j=0;j<5;++j){s.i32(node_id);Writer n;n.u32(scales[j]);n.u32(parameters[j]);n.u8(0xa2);pools[1].push_back({node_id++,n.data});}s.u8(0xa3);pools[2].push_back({i,s.data});}
    const std::array<int,4> gate=closed?std::array<int,4>{32,32,481,449}:std::array<int,4>{32,64,481,193};Writer m;m.i32(count);for(int i=0;i<count;++i)m.i32(i);m.u32((variable?0u:2u)|(quadratic?0u:1u)|retained);m.i32(0);for(int i=0;i<2;++i){m.i32(0);m.i32(-17);}for(int v:{128,128,385,closed?385:129})m.i32(v);for(int v:gate)m.i32(v);m.i32(64);m.i32(65);m.u8(0xa4);pools[3].push_back({0,m.data});
    const std::array<std::array<int,10>,2> cp=closed?std::array<std::array<int,10>,2>{{{128,160,64,160,64,128,64,96,128,96},{96,128,96,64,128,64,160,64,160,128}}}:std::array<std::array<int,10>,2>{{{128,160,64,160,64,128,64,96,128,96},{384,96,448,96,448,128,448,160,384,160}}};
    for(int i=0;i<2;++i){Writer p;p.u32(kind);p.u32(kind);p.u32(kind==1?0x3e800000:0x7fc12345);p.u32(kind==1?0x3f400000:0xffc54321);for(int j=0;j<10;++j){const bool inactive=(kind!=2&&(j==2||j==3||j==6||j==7))||((kind==0||kind==3)&&(j==4||j==5));p.i32(inactive?std::numeric_limits<int>::max():cp[i][j]);}p.u8(0xa5);pools[4].push_back({64+i,p.data});}
    Writer line;line.i32(1);line.i32(0);line.i32(1);line.u32(0x41800000);line.u64(0xffffffff00000000ull);for(int v:gate)line.i32(v);line.u8(0xa6);pools[5].push_back({0,line.data});Writer header;for(int v:{closed?3:1,node_id-1,count-1,0,65,0})header.i32(v);header.u8(0xa7);Writer body;body.raw(vector_pools(pools));body.u8(0xa8);Writer owner;owner.section(header.data);owner.section(eh.rest());owner.section(body.data);owner.section(eb.rest());owner.raw(outer.rest());
    Writer top,lines,bundle,plane;if(closed)vector_refs(top,{0,1,2,3});else vector_refs(top,{0,1});vector_refs(top,{0});bundle.section(top.data);vector_refs(lines,{0});bundle.section(lines.data);plane.section(bundle.data);vector_refs(plane,{64,65,66});plane.u8(0xa9);return vector_file(64,32,depth,0x40004000,0x40000001,owner.data,plane.data,0,0,0xffff00000000ffffull);
}

inline Bytes vector_stored_line_fixture(int depth=32,unsigned kind=2,bool variable=false,bool closed=false,bool quadratic=false,std::uint32_t root=0x20000200,std::uint32_t plane=0x21210001){
    const auto seed=decode_cel(vector_ruler_profile_fixture(depth,kind,variable,closed,quadratic));Reader outer(seed.layers[0].specific);auto bh=outer.section(),eh=outer.section(),bb=outer.section(),eb=outer.section();Writer owner;owner.section(bh.rest());owner.section(bb.rest());owner.raw(outer.rest());Writer refs;
    if(plane==0x21210001||plane==0x21220001){Reader p(seed.layers[0].planes[0].specific);refs.raw(p.section().rest());}
    else{vector_refs(refs,{0});refs.u8(0xae);}
    return vector_file(64,32,depth,root,plane,owner.data,refs.data);
}

inline Bytes vector_shape_render_fixture(int depth=32){
    const auto seed=decode_cel(vector_paint_fixture(depth));Reader outer(seed.layers[0].specific);auto core=outer.section(),bh=core.section(),fh=core.section(),bb=core.section(),fb=core.section();
    VectorWirePools base,face;
    for(auto* pools:{&base,&face}){auto& body=pools==&base?bb:fb;for(auto& pool:*pools){auto r=body.section();while(r.remaining()){const auto id=r.i32();auto leaf=r.section();pool.push_back({id,leaf.rest()});}}}
    for(int id:{4,5}){Writer v;v.i32(id==4?128:384);v.i32(256);vector_refs(v,{4});v.u8(0x81);base[0].push_back({id,v.data});}
    Writer sub;for(int v:{4,5,128,256,1})sub.i32(v);vector_refs(sub,{});sub.u8(0x82);base[2].push_back({4,sub.data});
    Writer model;vector_refs(model,{4});model.u32(3);model.i32(0);for(int i=0;i<2;++i){model.i32(0);model.i32(-1);}for(int v:{128,256,385,257,112,240,401,273})model.i32(v);model.i32(-1);model.i32(-1);model.u8(0x83);base[3].push_back({1,model.data});
    Writer line;line.i32(1);line.i32(1);line.i32(1);line.u32(0x41800000);line.u64(0xffff00000000ffffull);for(int v:{112,240,401,273})line.i32(v);line.u8(0x84);base[5].push_back({0,line.data});
    Writer pigment;pigment.i32(0);pigment.u32(0x12340001);pigment.u64(0xffffffff00000000ull);pigment.u8(0x85);face[2][0].second=pigment.data;
    Writer nh;for(int v:{5,-1,4,1,-1,0})nh.i32(v);nh.u8(0x86);
    Writer eh,epool,eb;eh.i32(64);eh.u8(0x87);Writer shape;shape.i32(0);shape.i32(0);shape.u32(0x10000);for(int v:{-99,71,42,18})shape.i32(v);shape.u32(0x7fc12345);shape.i32(-11);shape.u8(0x88);epool.i32(64);epool.section(shape.data);eb.section(epool.data);eb.u8(0x89);
    Writer nc,owner;nc.section(nh.data);nc.section(fh.take(fh.remaining()));nc.section(eh.data);nc.section(vector_pools(base));nc.section(vector_pools(face));nc.section(eb.data);nc.raw(core.take(core.remaining()));owner.section(nc.data);owner.raw(outer.take(outer.remaining()));
    Writer topology,border,lines,paint,ps;vector_refs(topology,{4,5});vector_refs(topology,{1});border.section(topology.data);vector_refs(border,{});ps.section(border.data);vector_refs(lines,{0});ps.section(lines.data);vector_refs(paint,{0});vector_refs(paint,{});vector_refs(paint,{});ps.section(paint.data);vector_refs(ps,{64});ps.u8(0x8a);
    return vector_file(32,32,depth,0x40002000,0x40000002,owner.data,ps.data);
}

inline Bytes vector_shape_gradation_fixture(int depth=32){
    // Primitive pools/sections author the source. No typed archive encoder.
    const auto seed=decode_cel(vector_shape_render_fixture(depth));Reader outer(seed.layers[0].specific);auto core=outer.section(),bh=core.section(),fh=core.section(),sh=core.section(),bb=core.section(),fb=core.section(),sb=core.section();
    VectorWirePools pools;for(auto& pool:pools){auto r=fb.section();while(r.remaining()){const auto id=r.i32();auto leaf=r.section();pool.push_back({id,leaf.rest()});}}
    Writer face;face.i32(0);face.u32(0x12340002);face.i32(0);face.u8(0xb1);pools[2][0].second=face.data;pools[3].clear();
    for(int id:{0,1}){Writer node;node.u16(id?0:65535);node.u16(0);node.u16(id?65535:0);node.u16(65535);node.u32(id?0x3f800000:0);node.u8(0xb2);pools[3].push_back({id,node.data});}
    Writer grad;grad.u32(0x55550001);vector_refs(grad,{0,1});vector_refs(grad,{-17,0,0});for(int v:{128,128,384,128})grad.i32(v);grad.u32(0x7fc12345);grad.u8(0xb3);pools[4].push_back({0,grad.data});
    Writer nh;for(int v:{0,0,0,1,0,-1})nh.i32(v);nh.u8(0xb4);Writer nc,owner;nc.section(bh.take(bh.remaining()));nc.section(nh.data);nc.section(sh.take(sh.remaining()));nc.section(bb.take(bb.remaining()));nc.section(vector_pools(pools));nc.section(sb.take(sb.remaining()));nc.raw(core.take(core.remaining()));owner.section(nc.data);owner.raw(outer.take(outer.remaining()));
    Reader specific(seed.layers[0].planes[0].specific);auto border=specific.section(),lines=specific.section(),paint=specific.section();Writer np,ps;vector_refs(np,{0});vector_refs(np,{0});vector_refs(np,{});ps.section(border.take(border.remaining()));ps.section(lines.take(lines.remaining()));ps.section(np.data);ps.raw(specific.take(specific.remaining()));
    return vector_file(32,32,depth,0x40002000,0x40000002,owner.data,ps.data);
}

inline Bytes vector_shape_texture_leaf(int depth=32,bool compressed=false){
    Bytes pixels(std::size_t(256)*256*depth/8,0);
    if(depth==1){pixels[0]=0xc0;pixels[32]=0xc0;}
    else for(int y=0;y<2;++y)for(int x=0;x<2;++x){const std::array<std::array<unsigned,4>,4> colors{{{255,0,0,255},{0,255,0,255},{0,0,255,255},{255,255,255,255}}};const auto c=colors[y*2+x];const auto at=(std::size_t(y)*256+x)*(depth/8);
        for(int k=0;k<4;++k){const auto value=c[k==0?2:k==2?0:k];if(depth==32)pixels[at+k]=std::uint8_t(value);else pixels[at+k*2]=pixels[at+k*2+1]=std::uint8_t(value);}}
    Writer header,extent,blocks,image,framed,leaf;header.u16(0x100);header.u32(2);header.u32(2);header.u32(depth);header.f64(72);header.u32(1);header.u8(depth==1?0:3);header.u8(0xf1);
    for(int v:{0,0,2,2})extent.i32(v);extent.u8(compressed);extent.u8(0xf2);blocks.u8(1);blocks.u32(std::uint32_t(pixels.size()));
    if(compressed){uLongf n=compressBound(pixels.size());Bytes data(n);if(compress2(data.data(),&n,pixels.data(),pixels.size(),Z_DEFAULT_COMPRESSION)!=Z_OK)throw std::runtime_error("texture fixture compression failed");data.resize(n);blocks.u32(std::uint32_t(n));blocks.raw(data);}else blocks.raw(pixels);
    blocks.u8(0xf3);image.section(header.data);image.section(extent.data);image.section(blocks.data);image.u8(0xf4);framed.section(image.data);leaf.raw(framed.data);
    leaf.string(Bytes{0x81,0x40,0,0x0d,0xfe});leaf.u32(0x55aa0001);vector_refs(leaf,{-17,0,0});leaf.i32(128);leaf.i32(128);leaf.u32(0x43000000);leaf.u32(0x43000000);leaf.u32(0x80000000);leaf.u32(0);leaf.u8(0xf5);return leaf.data;
}
inline Bytes vector_shape_texture_fixture(int depth=32,int source_depth=32,bool compressed=false){
    // Independent primitive pool/Offscreen grammar, without typed encoders.
    const auto seed=decode_cel(vector_shape_render_fixture(depth));Reader outer(seed.layers[0].specific);auto core=outer.section(),bh=core.section(),fh=core.section(),sh=core.section(),bb=core.section(),fb=core.section(),sb=core.section();
    VectorWirePools pools;for(auto& pool:pools){auto r=fb.section();while(r.remaining()){const auto id=r.i32();auto leaf=r.section();pool.push_back({id,leaf.rest()});}}
    Writer face;face.i32(0);face.u32(0x12340004);face.i32(0);face.u8(0xb1);pools[2][0].second=face.data;pools[5].push_back({0,vector_shape_texture_leaf(source_depth,compressed)});
    Writer nh;for(int v:{0,0,0,0,-1,0})nh.i32(v);nh.u8(0xb4);Writer nc,owner;nc.section(bh.take(bh.remaining()));nc.section(nh.data);nc.section(sh.take(sh.remaining()));nc.section(bb.take(bb.remaining()));nc.section(vector_pools(pools));nc.section(sb.take(sb.remaining()));nc.raw(core.take(core.remaining()));owner.section(nc.data);owner.raw(outer.take(outer.remaining()));
    Reader specific(seed.layers[0].planes[0].specific);auto border=specific.section(),lines=specific.section(),paint=specific.section();Writer np,ps;vector_refs(np,{0});vector_refs(np,{});vector_refs(np,{0});ps.section(border.take(border.remaining()));ps.section(lines.take(lines.remaining()));ps.section(np.data);ps.raw(specific.take(specific.remaining()));
    return vector_file(32,32,depth,0x40002000,0x40000002,owner.data,ps.data);
}

inline Bytes vector_shape_curve_fixture(int depth=32,bool lens=false,unsigned material=1){
    const auto bytes=material==2?vector_shape_gradation_fixture(depth):material==4?vector_shape_texture_fixture(depth,depth,true):vector_shape_render_fixture(depth);
    const auto seed=decode_cel(bytes);Reader outer(seed.layers[0].specific);auto core=outer.section(),bh=core.section(),fh=core.section(),sh=core.section(),bb=core.section(),fb=core.section(),sb=core.section();VectorWirePools base,face;
    for(auto* pools:{&base,&face}){auto& body=pools==&base?bb:fb;for(auto& pool:*pools){auto r=body.section();while(r.remaining()){const auto id=r.i32();auto leaf=r.section();pool.push_back({id,leaf.rest()});}}}
    const std::array<std::array<int,2>,4> points{{{128,lens?256:128},{384,lens?256:128},{384,384},{128,384}}},controls{{{256,0},{lens?256:512,lens?512:256},{256,512},{0,256}}};const int n=lens?2:4;
    base[0].erase(base[0].begin(),base[0].begin()+4);base[2].erase(base[2].begin(),base[2].begin()+4);
    for(int id=0;id<n;++id){Writer v;v.i32(points[id][0]);v.i32(points[id][1]);vector_refs(v,{id,(id+n-1)%n});v.u8(0xc1);base[0].push_back({id,v.data});Writer sub;sub.i32(id);sub.i32((id+1)%n);sub.i32(controls[id][0]);sub.i32(controls[id][1]);sub.i32(0);vector_refs(sub,{});sub.u8(0xc2);base[2].push_back({id,sub.data});}
    Writer model;if(lens)vector_refs(model,{0,1});else vector_refs(model,{0,1,2,3});model.u32(2);model.i32(-1);model.i32(0);model.i32(0);model.i32(1);model.i32(0);const std::array<int,4> bounds{lens?128:0,0,lens?385:513,513};for(int v:bounds)model.i32(v);for(int i=0;i<4;++i)model.i32(0);model.i32(-1);model.i32(-1);model.u8(0xc3);base[3][0].second=model.data;
    const auto loop=[&](int selector,int region){Writer w;w.i32(1);w.i32(0);w.i32(selector);w.i32(region);for(int v:bounds)w.i32(v);w.u8(0xc4);return w.data;};face[0][0].second=loop(0,-1);Writer region;region.section(loop(1,0));vector_refs(region,{});vector_refs(region,{0});region.u8(0xc5);face[1][0].second=region.data;
    Writer nc,owner;nc.section(bh.rest());nc.section(fh.rest());nc.section(sh.rest());nc.section(vector_pools(base));nc.section(vector_pools(face));nc.section(sb.rest());nc.raw(core.rest());owner.section(nc.data);owner.raw(outer.rest());return vector_file(32,32,depth,0x40002000,0x40000002,owner.data,seed.layers[0].planes[0].specific);
}

inline Bytes vector_shape_ellipse_fixture(int depth=32){
    const auto seed=decode_cel(vector_shape_curve_fixture(depth));Reader outer(seed.layers[0].specific);auto core=outer.section(),bh=core.section(),fh=core.section(),sh=core.section(),bb=core.section(),fb=core.section(),sb=core.section();VectorWirePools base,face;
    for(auto* pools:{&base,&face}){auto& body=pools==&base?bb:fb;for(auto& pool:*pools){auto r=body.section();while(r.remaining()){const auto id=r.i32();auto leaf=r.section();pool.push_back({id,leaf.rest()});}}}
    std::erase_if(base[0],[](const auto& r){return r.first<4;});std::erase_if(base[2],[](const auto& r){return r.first<4;});
    constexpr std::array<std::array<int,2>,8> xy{{{320,192},{282,282},{192,320},{102,282},{65,192},{102,102},{192,64},{282,102}}},controls{{{320,245},{245,320},{139,319},{64,245},{65,139},{139,64},{245,65},{320,139}}};
    for(int i=0;i<8;++i){Writer v;v.i32(xy[i][0]);v.i32(xy[i][1]);vector_refs(v,{10+i,10+(i+7)%8});base[0].push_back({10+i,v.data});Writer sub;sub.i32(10+i);sub.i32(10+(i+1)%8);sub.i32(controls[i][0]);sub.i32(controls[i][1]);sub.i32(0);vector_refs(sub,{});base[2].push_back({10+i,sub.data});}
    Writer model;vector_refs(model,{10,11,12,13,14,15,16,17});model.u32(2);model.i32(-1);model.i32(0);model.i32(0);model.i32(1);model.i32(0);for(int v:{64,64,321,321,0,0,0,0,-1,-1})model.i32(v);base[3][0].second=model.data;
    const auto loop=[](int selector,int region){Writer w;w.i32(1);w.i32(0);w.i32(selector);w.i32(region);for(int v:{64,64,321,321})w.i32(v);return w.data;};face[0][0].second=loop(0,-1);Writer region;region.section(loop(1,0));vector_refs(region,{});vector_refs(region,{0});face[1][0].second=region.data;
    Reader extension(sb.take(sb.remaining()));auto pool=extension.section();Writer epool,eb;while(pool.remaining()){const auto id=pool.i32();auto leaf=pool.section();leaf.i32();Writer out;out.i32(-17);out.raw(leaf.rest());epool.i32(id);epool.section(out.data);}eb.section(epool.data);eb.raw(extension.rest());Writer header;for(int v:{17,-1,17,1,-1,0})header.i32(v);
    Writer nc,owner;nc.section(header.data);nc.section(fh.rest());nc.section(sh.rest());nc.section(vector_pools(base));nc.section(vector_pools(face));nc.section(eb.data);nc.raw(core.rest());owner.section(nc.data);auto border=outer.section(),common=border.section(),specific=border.section(),topology=specific.section();const auto vertices=topology.i32();topology.take(std::size_t(vertices)*4);const auto models=topology.i32();topology.take(std::size_t(models)*4);Writer nt,ns,nb;vector_refs(nt,{10});vector_refs(nt,{0});nt.raw(topology.rest());ns.section(nt.data);ns.raw(specific.rest());nb.section(common.rest());nb.section(ns.data);nb.raw(border.rest());owner.section(nb.data);owner.raw(outer.rest());return vector_file(32,32,depth,0x40002000,0x40000002,owner.data,seed.layers[0].planes[0].specific);
}

inline Bytes vector_shape_closed_outline_fixture(int depth=32,int selector=1){
    const auto seed=decode_cel(vector_shape_ellipse_fixture(depth));Reader outer(seed.layers[0].specific);auto core=outer.section(),bh=core.section(),fh=core.section(),sh=core.section(),bb=core.section(),fb=core.section(),sb=core.section();VectorWirePools base;
    for(auto& pool:base){auto r=bb.section();while(r.remaining()){const auto id=r.i32();auto leaf=r.section();pool.push_back({id,leaf.rest()});}}
    for(auto& record:base[3]){Reader r(record.second);Writer model;const auto n=r.i32();model.i32(n);model.raw(r.take(std::size_t(n)*4));model.u32(r.u32());r.i32();model.i32(record.first==0?0:-17);model.raw(r.take(32));for(int j=0;j<4;++j){const auto old=r.i32();model.i32(record.first==0?std::array<int,4>{47,47,338,338}[j]:old);}model.raw(r.rest());record.second=model.data;}
    Writer line;line.i32(1);line.i32(0);line.i32(selector);line.u32(0x41800000);line.u64(0xffff00000000ffffull);for(int v:{47,47,338,338})line.i32(v);line.u8(0xdb);base[5][0].second=line.data;
    auto pool=sb.section();Writer epool,eb;while(pool.remaining()){const auto id=pool.i32();auto leaf=pool.section();leaf.i32();Writer ext;ext.i32(0);ext.raw(leaf.rest());epool.i32(id);epool.section(ext.data);}eb.section(epool.data);eb.raw(sb.rest());Writer nc,owner;nc.section(bh.rest());nc.section(fh.rest());nc.section(sh.rest());nc.section(vector_pools(base));nc.section(fb.rest());nc.section(eb.data);nc.raw(core.rest());owner.section(nc.data);owner.raw(outer.rest());return vector_file(32,32,depth,0x40002000,0x40000002,owner.data,seed.layers[0].planes[0].specific);
}

inline Bytes vector_shape_null_corner_fixture(int depth=32){
    // Author a Line-only closed rectangle with stored NULL descriptors. Loading
    // this archive does not reconstruct the editor's ninety-degree join.
    const auto seed=decode_cel(vector_shape_render_fixture(depth));Reader outer(seed.layers[0].specific);auto core=outer.section(),bh=core.section(),fh=core.section(),sh=core.section(),bb=core.section(),fb=core.section(),sb=core.section();VectorWirePools base;
    for(auto& pool:base){auto r=bb.section();while(r.remaining()){const auto id=r.i32();auto leaf=r.section();pool.push_back({id,leaf.rest()});}}
    std::erase_if(base[0],[](const auto& r){return r.first>=4;});std::erase_if(base[2],[](const auto& r){return r.first>=4;});
    constexpr std::array<std::array<int,2>,4> xy{{{128,128},{384,128},{384,384},{128,384}}};
    for(int i=0;i<4;++i){Writer v;v.i32(xy[i][0]);v.i32(xy[i][1]);vector_refs(v,{4+i,4+(i+3)%4});v.u8(0xc1);base[0].push_back({4+i,v.data});Writer sub;sub.i32(4+i);sub.i32(4+(i+1)%4);sub.i32((xy[i][0]+xy[(i+1)%4][0])/2);sub.i32((xy[i][1]+xy[(i+1)%4][1])/2);sub.i32(1);vector_refs(sub,{});sub.u8(0xc2);base[2].push_back({4+i,sub.data});}
    Writer model;vector_refs(model,{4,5,6,7});model.u32(3);model.i32(0);for(int i=0;i<2;++i){model.i32(0);model.i32(-17);}for(int v:{128,128,385,385,96,96,417,417,-17,-17})model.i32(v);model.u8(0xc3);base[3][1].second=model.data;
    Writer line;line.i32(1);line.i32(1);line.i32(1);line.u32(0x42000000);line.u64(0xffff00000000ffffull);for(int v:{96,96,417,417})line.i32(v);line.u8(0xc4);base[5][0].second=line.data;
    auto pool=sb.section();Writer epool,eb;while(pool.remaining()){const auto id=pool.i32();auto leaf=pool.section();Writer ext;ext.i32(leaf.i32());leaf.i32();ext.i32(-17);ext.raw(leaf.rest());epool.i32(id);epool.section(ext.data);}eb.section(epool.data);eb.raw(sb.rest());
    Writer header;for(int v:{7,-1,7,1,-1,0})header.i32(v);header.u8(0xc5);Writer nc,owner;nc.section(header.data);nc.section(fh.rest());nc.section(sh.rest());nc.section(vector_pools(base));nc.section(fb.rest());nc.section(eb.data);nc.raw(core.rest());owner.section(nc.data);owner.raw(outer.rest());return vector_file(32,32,depth,0x40002000,0x40000002,owner.data,seed.layers[0].planes[0].specific);
}

inline Bytes vector_shape_profile_fixture(int depth=32,unsigned kind=2,bool closed=false,int selector=1,std::uint32_t retained=0){
    const auto seed=decode_cel(closed?vector_shape_null_corner_fixture(depth):vector_shape_render_fixture(depth));Reader outer(seed.layers[0].specific);auto core=outer.section(),bh=core.section(),fh=core.section(),sh=core.section(),bb=core.section(),fb=core.section(),sb=core.section();VectorWirePools base;
    for(auto& pool:base){auto r=bb.section();while(r.remaining()){const auto id=r.i32();auto leaf=r.section();pool.push_back({id,leaf.rest()});}}
    for(auto& record:base[3]){Reader r(record.second);Writer m;const auto count=r.i32();m.i32(count);m.raw(r.take(std::size_t(count)*4));m.u32(r.u32()|retained);m.raw(r.take(52));for(int j=0;j<2;++j){const auto old=r.i32();m.i32(record.first==1?64+j:old);}m.raw(r.rest());record.second=m.data;}
    const std::array<std::array<int,10>,2> xy=closed?std::array<std::array<int,10>,2>{{{128,160,64,160,64,128,64,96,128,96},{96,128,96,64,128,64,160,64,160,128}}}:std::array<std::array<int,10>,2>{{{128,288,64,288,64,256,64,224,128,224},{384,224,448,224,448,256,448,288,384,288}}};
    for(int i=0;i<2;++i){Writer cp;cp.u32(kind);cp.u32(kind);cp.u32(kind==1?0x3e800000:0x7fc12345);cp.u32(kind==1?0x3f400000:0xffc54321);for(int j=0;j<10;++j){const bool inactive=(kind!=2&&(j==2||j==3||j==6||j==7))||((kind==0||kind==3)&&(j==4||j==5));cp.i32(inactive?(j&1?std::numeric_limits<int>::min():std::numeric_limits<int>::max()):xy[i][j]);}cp.u8(0xe1+i);base[4].push_back({64+i,cp.data});}
    for(auto& record:base[5])if(record.first==0){Reader r(record.second);Writer line;line.i32(r.i32());line.i32(r.i32());r.i32();line.i32(selector);line.raw(r.rest());record.second=line.data;}
    Writer header;for(int i=0;i<6;++i){const auto value=bh.i32();header.i32(i==4?65:value);}header.raw(bh.rest());Writer nc,owner;nc.section(header.data);nc.section(fh.rest());nc.section(sh.rest());nc.section(vector_pools(base));nc.section(fb.rest());nc.section(sb.rest());nc.raw(core.rest());owner.section(nc.data);owner.raw(outer.rest());return vector_file(32,32,depth,0x40002000,0x40000002,owner.data,seed.layers[0].planes[0].specific);
}

inline Bytes vector_shape_variable_profile_fixture(int depth=32,unsigned kind=2,bool closed=false,bool quadratic=false,std::uint32_t retained=0){
    // Author wire nodes independently. Native loader overwrites the first
    // and last parameter NaNs with effective0/1, retaining raw payloads.
    const auto seed=decode_cel(vector_shape_profile_fixture(depth,kind,closed,1,retained));Reader outer(seed.layers[0].specific);auto core=outer.section(),bh=core.section(),fh=core.section(),sh=core.section(),bb=core.section(),fb=core.section(),sb=core.section();VectorWirePools base;
    for(auto& pool:base){auto r=bb.section();while(r.remaining()){const auto id=r.i32();auto leaf=r.section();pool.push_back({id,leaf.rest()});}}
    const std::array<std::uint32_t,5> scales{0x3f000000,0x3f800000,0x40000000,0x3f800000,0x3f000000};
    const std::array<std::uint32_t,5> parameters{0x7fc12345,0x3e800000,0x3f000000,0x3f400000,0xffc54321};
    base[1].clear();int node_id=0;
    for(auto& record:base[2]){Reader r(record.second);Writer s;const auto a=r.i32(),b=r.i32(),cx=r.i32(),cy=r.i32(),model=r.i32();s.i32(a);s.i32(b);s.i32(model==1&&!closed?256:cx);s.i32(cy);s.i32(model);const auto count=r.i32();r.take(std::size_t(count)*4);s.i32(5);for(int i=0;i<5;++i){s.i32(node_id);Writer n;n.u32(scales[i]);n.u32(parameters[i]);n.u8(0xa1);base[1].push_back({node_id++,n.data});}s.raw(r.rest());record.second=s.data;}
    for(auto& record:base[3]){Reader r(record.second);Writer m;const auto count=r.i32();m.i32(count);m.raw(r.take(std::size_t(count)*4));const auto flags=r.u32();m.u32(record.first==1?(quadratic?0u:1u)|retained:flags&~2u);m.raw(r.rest());record.second=m.data;}
    Writer header;for(int i=0;i<6;++i){const auto value=bh.i32();header.i32(i==1?node_id-1:value);}header.raw(bh.rest());Writer nc,owner;nc.section(header.data);nc.section(fh.rest());nc.section(sh.rest());nc.section(vector_pools(base));nc.section(fb.rest());nc.section(sb.rest());nc.raw(core.rest());owner.section(nc.data);owner.raw(outer.rest());return vector_file(32,32,depth,0x40002000,0x40000002,owner.data,seed.layers[0].planes[0].specific);
}

inline Bytes vector_shape_trim_profile_fixture(int depth=32,bool forward=true,float lower=.2f,float upper=.8f,std::uint32_t retained=0){
    // A=(128,256),C=(256,0),E=(384,256),H32. Native quarter length
    // gives N5 at144DPI. Kind1 gates only the selected original sample side.
    const auto seed=decode_cel(vector_shape_profile_fixture(depth,1,false,1,retained));Reader outer(seed.layers[0].specific);auto core=outer.section(),bh=core.section(),fh=core.section(),sh=core.section(),bb=core.section(),fb=core.section(),sb=core.section();VectorWirePools base;
    for(auto& pool:base){auto r=bb.section();while(r.remaining()){const auto id=r.i32();auto leaf=r.section();pool.push_back({id,leaf.rest()});}}
    Writer sub;for(int v:{4,5,256,0,1})sub.i32(v);vector_refs(sub,{});sub.u8(0xf1);base[2][4].second=sub.data;Writer model;vector_refs(model,{4});model.u32(2|retained);model.i32(0);for(int i=0;i<2;++i){model.i32(0);model.i32(-17);}for(int v:{128,0,385,257,96,-32,417,289,64,65})model.i32(v);model.u8(0xf2);base[3][1].second=model.data;Writer line;line.i32(1);line.i32(1);line.i32(1);line.u32(0x42000000);line.u64(0xffff00000000ffffull);for(int v:{96,-32,417,289})line.i32(v);line.u8(0xf3);base[5][0].second=line.data;
    for(int i=0;i<2;++i){const float first=i?(forward?upper:0):(forward?1:lower),second=i?(forward?0:upper):(forward?lower:1);Writer cp;cp.u32(1);cp.u32(1);cp.u32(std::bit_cast<std::uint32_t>(first));cp.u32(std::bit_cast<std::uint32_t>(second));for(int j=0;j<5;++j){const bool inactive=j==1||j==3;cp.i32(inactive?std::numeric_limits<int>::max():(i?384:128));cp.i32(inactive?std::numeric_limits<int>::min():256);}cp.u8(0xf4+i);base[4][i].second=cp.data;}
    auto pool=sb.section();Writer epool,eb;while(pool.remaining()){const auto id=pool.i32();auto leaf=pool.section();Writer shape;shape.i32(leaf.i32());leaf.i32();shape.i32(-17);shape.raw(leaf.rest());epool.i32(id);epool.section(shape.data);}eb.section(epool.data);eb.raw(sb.rest());Writer nc,owner;nc.section(bh.rest());nc.section(fh.rest());nc.section(sh.rest());nc.section(vector_pools(base));nc.section(fb.rest());nc.section(eb.data);nc.raw(core.rest());owner.section(nc.data);owner.raw(outer.rest());return vector_file(32,32,depth,0x40002000,0x40000002,owner.data,seed.layers[0].planes[0].specific);
}

}
