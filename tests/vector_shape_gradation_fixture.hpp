#pragma once
#include "retas/gradation_tool.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "retas/vector_extension_archive.hpp"
namespace shape_gradation_fixture {
using namespace retas;
constexpr std::uint64_t red=0xffff00000000ffffull,blue=0xffffffff00000000ull;
inline GradationToolSettings settings(){GradationToolSettings s;s.stops={{red,0},{blue,1}};s.add=INT32_MIN;return s;}
inline constexpr GradationAxisPacket axis{128,128,384,128,1};
inline void refs(Writer& w,const std::vector<int>& values){w.i32(int(values.size()));for(int id:values)w.i32(id);}
inline void lists(Plane& p,const std::vector<int>& faces,const std::vector<int>& grads,const std::vector<int>& textures,const std::vector<int>& shapes){Reader r(p.specific);auto bundle=r.section(),line=r.section(),paint=r.section();for(int i=0;i<3;++i){const int n=paint.i32();paint.take(std::size_t(n)*4);}const int n=r.i32();r.take(std::size_t(n)*4);Writer w,f;refs(f,faces);refs(f,grads);refs(f,textures);f.raw(paint.rest());w.section(bundle.rest());w.section(line.rest());w.section(f.data);refs(w,shapes);w.raw(r.rest());p.specific=w.data;}
inline Plane empty_peer(const Plane& source,const std::vector<int>& faces={},const std::vector<int>& grads={},const std::vector<int>& textures={}){Plane p=source;Writer topology,bundle,line,paint,out;refs(topology,{});refs(topology,{});bundle.section(topology.data);refs(bundle,{});refs(line,{});refs(paint,faces);refs(paint,grads);refs(paint,textures);out.section(bundle.data);out.section(line.data);out.section(paint.data);refs(out,{});p.specific=out.data;return p;}
inline DocumentData source(int depth=32,int occurrences=1){auto d=decode_cel(retas_test::vector_shape_render_fixture(depth));auto& l=d.layers[0];l.common.flags[2]=0;l.planes[0].common.flags[2]=0;l.planes[0].common.flags[3]=1;if(occurrences>1){auto a=decode_vector_shape_archive(l);std::vector<int> shapes{64};for(int i=1;i<occurrences;++i){a.shapes.push_back({64+i,a.shapes[0].value,{0x88}});shapes.push_back(64+i);}a.high_water=63+occurrences;l.specific=encode_vector_shape_archive(a);lists(l.planes[0],{0},{},{},shapes);}return d;}
// A Shape borrows its stored Line from an ordinary sibling. A separate
// ordinary Paint sibling owns an additional solid Face in the same Region.
inline DocumentData companions(int depth,unsigned line_family,unsigned paint_family,bool hidden=false){
    auto d=source(depth);auto& l=d.layers[0];auto current=l.planes[0];
    Reader r(current.specific);const auto bundle=r.section().rest(),lines=r.section().rest(),paint=r.section().rest(),tail=r.rest();
    Reader b(bundle);const auto topology=b.section().rest(),region_tail=b.rest();
    const bool vertex=line_family==0x21210001u||line_family==0x21220001u;
    auto line=current;line.family=line_family;line.common.flags[3]=0;line.common.flags[1]=!hidden;
    Writer line_wire;if(vertex){line_wire.section(topology);line_wire.section(lines);}else line_wire.raw(lines);
    line_wire.u8(0xe1);line.specific=line_wire.data;
    Writer empty_topology,new_bundle,empty_lines,current_wire;
    refs(empty_topology,{});refs(empty_topology,{});
    new_bundle.section(vertex?empty_topology.data:topology);new_bundle.raw(region_tail);
    refs(empty_lines,{});current_wire.section(new_bundle.data);current_wire.section(empty_lines.data);current_wire.section(paint);current_wire.raw(tail);current.specific=current_wire.data;
    auto other=current;other.family=paint_family;other.common.flags[3]=0;other.common.flags[1]=!hidden;
    Writer face_wire;refs(face_wire,{1});refs(face_wire,{});refs(face_wire,{});face_wire.u8(0xe2);other.specific=face_wire.data;
    auto a=decode_vector_shape_archive(l);
    // Keep the borrowed stroke above the Face so an omitted Line draw is
    // observable independently of the opaque gradient fill.
    for(auto& v:a.paint.base.vertices)if(v.index==4||v.index==5)v.value.y=64;
    for(auto& sc:a.paint.base.subcurves)if(sc.index==4)sc.value.control_y=64;
    for(auto& mc:a.paint.base.models)if(mc.index==1)for(unsigned i:{1u,3u,5u,7u})mc.value.scalars[i]-=192;
    a.paint.base.lines[0].value.archived_bounds.top-=192;a.paint.base.lines[0].value.archived_bounds.bottom-=192;
    a.paint.faces.push_back({1,{0,1,red,-1},{0xe3}});a.paint.regions[0].value.faces.push_back(1);a.paint.face_high_water[2]=1;l.specific=encode_vector_shape_archive(a);
    l.planes={line,current,other};l.current_plane=1;return d;
}
// Independent literal final records for one, two or three repeated first-Face
// assignments. IDs/H come from the static slot oracle, not the editor.
inline DocumentData expected(DocumentData d,int occurrences=1){auto& l=d.layers[0];auto a=decode_vector_shape_archive(l);const int g=occurrences==2?1:0,n=occurrences==2?3:1;auto& f=a.paint.faces[0].value;f.flags=0x12340002;f.color=0;f.material=g;
    a.paint.gradnodes.resize(1);for(int i=0;i<2;++i){Writer w;for(auto lane:(i?std::array<unsigned,4>{0,0,65535,65535}:std::array<unsigned,4>{65535,0,0,65535}))w.u16(lane);w.u32(i?0x3f800000:0);a.paint.gradnodes.push_back({n+i,w.data,{}});}
    Writer material;material.u32(1);retas_test::vector_refs(material,{n,n+1});retas_test::vector_refs(material,{0});for(int v:{128,128,384,128})material.i32(v);material.u32(0x3f800000);a.paint.gradations={{g,material.data,{}}};a.paint.face_high_water[3]=occurrences==1?2:4;a.paint.face_high_water[4]=g;l.runtime_vector_high_water[9]=a.paint.face_high_water[3];l.runtime_vector_high_water[10]=g;l.specific=encode_vector_shape_archive(a);std::vector<int> shapes;for(int i=0;i<occurrences;++i)shapes.push_back(64+i);lists(l.planes[std::size_t(l.current_plane)],{0},{g},{},shapes);return d;}
}
