#pragma once
#include "eps_export_fixture.hpp"
namespace swf_fixture {
using namespace retas;
inline Bytes hex(std::string_view s){Bytes out;unsigned n{};bool high=true;for(char c:s){if(c==' ')continue;const unsigned v=c<='9'?unsigned(c-'0'):unsigned(c-'a'+10);if(high)n=v<<4;else out.push_back(std::uint8_t(n|v));high=!high;}return out;}
inline void stage(DocumentData& d){for(int id=6;id<10;++id)d.base.lengths[std::size_t(id)]={0,0,144};d.layers[0].common.resolution=90;}
inline DocumentData line_source(int variant=0,int depth=32,unsigned alias=0x21210001){auto d=eps_fixture::line_source(variant,depth,alias);stage(d);return d;}
inline DocumentData paint_source(int variant=0,int depth=32,unsigned alias=0x22100001){
    auto d=eps_fixture::paint_source(variant==3?3:variant==4?4:0,depth,alias);stage(d);auto a=decode_vector_paint_archive(d.layers[0]);
    // The outside Loop has an actual unpainted outside Region. Native SWF
    // unconditionally dereferences both Model sideLoop/parentRegion chains.
    a.loops[0].value.region=1;VectorArchiveRegion outside;outside.outer.region=1;outside.holes={0};a.regions.push_back({1,outside,{}});a.face_high_water[1]=1;
    if(variant==1||variant==2||variant==5||variant==6){
        a.faces[0].value.flags=2;a.faces[0].value.material=0;a.face_high_water[3]=1;a.face_high_water[4]=0;a.gradnodes={{0,encode_vector_gradnode({0x1234c00080000100ull,0,{}}),{}},{1,encode_vector_gradnode({0xff000100ffffc000ull,0x3f800000,{}}),{}}};
        VectorArchiveGradation g;g.flags=variant==2?2:variant==6?0xffff0033:1;g.stops={0,1};g.faces={0};g.start_x=0;g.start_y=0;g.end_x=96;g.end_y=variant==5?96:0;g.minor_ratio_bits=0x3f000000;
        a.gradations={{0,encode_vector_gradation(g),{}}};Writer refs;retas_test::vector_refs(refs,{0});retas_test::vector_refs(refs,{0});retas_test::vector_refs(refs,{});d.active_plane()->specific=refs.data;
    }
    if(variant==7)a.faces[0].value.color=0x1234c00080000100ull;
    d.layers[0].specific=encode_vector_paint_archive(a);return d;
}
// Complete byte literals derived from the native tag/bit grammar. They are
// neither produced by encode_swf nor copied from a native-runtime capture.
Bytes line_expected(int variant=0);
Bytes paint_expected(int variant=0);
Bytes blank_expected();
}
namespace swf_fixture {
inline DocumentData mixed_source(bool reverse=false){
    auto d=paint_source();auto a=decode_vector_paint_archive(d.layers[0]);auto seed=line_source(0,32,0x21120001);auto b=decode_vector_line_archive(seed.layers[0]);
    for(auto v:b.vertices){v.index+=4;for(auto& id:v.value.subcurves)id+=4;a.base.vertices.push_back(std::move(v));}
    for(auto s:b.subcurves){s.index+=4;s.value.vertex_a+=4;s.value.vertex_b+=4;s.value.model+=1;a.base.subcurves.push_back(std::move(s));}
    for(auto m:b.models){m.index+=1;for(auto& id:m.value.subcurves)id+=4;a.base.models.push_back(std::move(m));}
    for(auto l:b.lines){for(auto& member:l.value.members)member.model+=1;a.base.lines.push_back(std::move(l));}
    a.base.high_water[0]=5;a.base.high_water[2]=4;a.base.high_water[3]=1;a.base.high_water[5]=0;d.layers[0].specific=encode_vector_paint_archive(a);d.layers[0].planes.push_back(seed.layers[0].planes[0]);if(reverse)std::swap(d.layers[0].planes[0],d.layers[0].planes[1]);return d;
}
inline DocumentData hole_source(bool empty_bounds=false){auto d=line_source(0,32,0x21120001);auto a=decode_vector_line_archive(d.layers[0]);auto empty=a.lines[0];empty.index=1;empty.value.members.clear();empty.value.half_width_bits=0x7fc12345;if(empty_bounds)empty.value.archived_bounds={};a.lines.push_back(empty);a.high_water[5]=1;d.layers[0].specific=encode_vector_line_archive(a);auto first=d.active_plane()[0];Writer refs;retas_test::vector_refs(refs,{1});first.specific=refs.data;d.layers[0].planes.insert(d.layers[0].planes.begin(),first);return d;}
Bytes mixed_expected(bool reverse=false);
Bytes hole_expected(bool empty_bounds=false);
Bytes stage_expected(int kind);
Bytes duplicate_style_expected(bool alpha_key=false);
}
namespace swf_fixture {
inline DocumentData many_styles_source(int count){auto d=paint_source();auto a=decode_vector_paint_archive(d.layers[0]);const auto first=a.faces[0];a.faces.clear();a.regions[0].value.faces.clear();Writer refs;refs.i32(count);for(int id=0;id<count;++id){auto f=first;f.index=id;if(id)f.value.color=0xffff000000000000ull|std::uint64_t(255-id)<<8;a.faces.push_back(f);a.regions[0].value.faces.push_back(id);refs.i32(id);}a.face_high_water[2]=count-1;retas_test::vector_refs(refs,{});retas_test::vector_refs(refs,{});d.layers[0].specific=encode_vector_paint_archive(a);d.active_plane()->specific=refs.data;return d;}
Bytes many_styles_expected(int count);
Bytes many_stops_expected();
inline DocumentData many_stops_source(int count=255){auto d=paint_source(1);auto a=decode_vector_paint_archive(d.layers[0]);auto g=decode_vector_gradation(a.gradations[0].value);g.stops.clear();a.gradnodes.clear();for(int id=0;id<count;++id){a.gradnodes.push_back({id,encode_vector_gradnode({0x1234c00080000100ull,0,{}}),{}});g.stops.push_back(id);}a.face_high_water[3]=count-1;a.gradations[0].value=encode_vector_gradation(g);d.layers[0].specific=encode_vector_paint_archive(a);return d;}
}
namespace swf_fixture {
inline DocumentData expansion_source(){auto source=line_source();auto a=decode_vector_line_archive(source.layers[0]);const auto sc=a.subcurves[0];a.subcurves.clear();a.models[0].value.subcurves.clear();a.vertices[0].value.subcurves.clear();a.vertices[1].value.subcurves.clear();for(int i=0;i<2048;++i){auto s=sc;s.index=i;a.subcurves.push_back(s);a.models[0].value.subcurves.push_back(i);a.vertices[0].value.subcurves.push_back(i);a.vertices[1].value.subcurves.push_back(i);}a.high_water[2]=2047;a.lines[0].value.members.assign(20000,{0,1});source.layers[0].specific=encode_vector_line_archive(a);return source;}
}
