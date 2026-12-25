#pragma once
#include "vector_document_geometry_fixture.hpp"
#include <bit>
namespace eps_fixture {
using namespace retas;using namespace retas_test;
inline Bytes bytes(std::string_view s){return {s.begin(),s.end()};}
inline std::string header(std::string_view box="0.000 0.000 6.000 3.000"){return "%!PS-Adobe-3.0 EPSF-3.0\n%Creator: PaintMan\n\n%%BoundingBox: "+std::string(box)+"\n\n";}
inline std::string line_body(int variant=0){
    if(variant==4)return "stroke\n\n";
    const auto width=variant==3||variant==11?"3.000":variant==10?"4.000":"2.000";
    std::string s="0.250 0.500 0.750 setrgbcolor\n";s+=std::string(width)+" setlinewidth\n";
    if(variant==2)s+="6.000 3.000 moveto\n4.000 1.000 2.000 1.000 0.000 3.000 curveto\n";
    else if(variant==1||variant==9)s+="0.000 3.000 moveto\n2.000 1.000 4.000 1.000 6.000 3.000 curveto\n";
    else if(variant==5)s+="1.000 1.000 moveto\n7.000 1.000 lineto\n";
    else if(variant==6||variant==10||variant==14)s+="0.000 3.000 moveto\n6.000 3.000 lineto\n12.000 3.000 lineto\n";
    else if(variant==13)s+="0.000 3.000 moveto\n6.000 3.000 lineto\n12.000 3.000 lineto\n";
    else if(variant==11)s+="0.000 3.000 moveto\n6.000 3.000 lineto\n6.000 3.000 lineto\n";
    else if(variant==12)s+="0.000 7.000 moveto\n6.000 7.000 lineto\n";
    else if(variant==7)s+="0.000 3.000 moveto\n-0.042 1.000 1.958 1.000 6.000 3.000 curveto\n";
    else if(variant==8)s+="0.000 3.000 moveto\n0.000 3.000 2.000 3.000 6.000 3.000 curveto\n";
    else s+="0.000 3.000 moveto\n6.000 3.000 lineto\n";
    return s+"stroke\n\n";
}
inline Bytes line_expected(int variant=0){return bytes(header(variant==6||variant==10||variant==14?"0.000 0.000 18.000 3.000":variant==12?"1.000 2.000 7.000 5.000":variant==13?"0.000 0.000 12.000 3.000":"0.000 0.000 6.000 3.000")+line_body(variant)+"%%EOF\n");}
inline DocumentData line_source(int variant=0,int depth=32,unsigned alias=0x21210001){
    auto d=decode_cel(vector_line_fixture(depth,0x22100000,alias));auto& l=d.layers[0];l.common.resolution=72;auto a=decode_vector_line_archive(l);
    a.vertices[0].value.x=a.vertices[0].value.y=0;a.vertices[1].value.x=96;a.vertices[1].value.y=0;a.subcurves[0].value.control_x=48;a.subcurves[0].value.control_y=48;a.lines[0].value.archived_bounds={0,0,96,48};a.lines[0].value.color=0x1234c00080004000ull;
    if(variant==1||variant==2||variant==7||variant==8||variant==9)a.models[0].value.flags=2;
    if(variant==2)a.lines[0].value.members[0].selector=0;
    if(variant==3||variant==11){a.models[0].value.flags=1;a.scales={{0,{0x3f000000,0x7fc12345},{}},{1,{0x40200000,0x7fc23456},{}}};a.subcurves[0].value.scales={0,1};a.high_water[1]=1;}
    if(variant==4){a.lines[0].value.members.clear();a.lines[0].value.half_width_bits=0x7fc12345;a.models[0].value.line=-1;}
    if(variant==5)a.lines[0].value.archived_bounds={-16,-32,80,16};
    if(variant==6||variant==10||variant==14){a.vertices.push_back({2,{192,0,{1}},{}});a.vertices.push_back({3,{288,0,{1}},{}});auto sc=a.subcurves[0];sc.index=1;sc.value.vertex_a=2;sc.value.vertex_b=3;sc.value.model=1;a.subcurves.push_back(sc);auto m=a.models[0];m.index=1;m.value.flags=1;m.value.subcurves={1};a.models.push_back(m);a.lines[0].value.members.push_back({1,0});a.lines[0].value.archived_bounds.right=288;a.high_water[0]=3;a.high_water[2]=a.high_water[3]=1;
        if(alias==0x21210001||alias==0x21220001){Writer t,ll,p;vector_refs(t,{0,1,2,3});vector_refs(t,{0,1});vector_refs(ll,{0});p.section(t.data);p.section(ll.data);l.planes[0].specific=p.data;}}
    if(variant==10){a.models[0].value.flags=1;a.models[1].value.flags=3;a.scales={{0,{0x3f000000,0x7fc12345},{}},{1,{0x3fc00000,0x7fc23456},{}},{2,{0x40800000,0x7fc34567},{}}};a.subcurves[0].value.scales={0,1};a.subcurves[1].value.scales={2};a.high_water[1]=2;}
    if(variant==11)a.lines[0].value.members.push_back({0,1});
    if(variant==12)a.lines[0].value.archived_bounds={16,32,112,80};
    if(variant==13){a.vertices.push_back({2,{192,0,{1}},{}});auto sc=a.subcurves[0];sc.index=1;sc.value.vertex_a=-1;sc.value.vertex_b=2;a.subcurves.push_back(sc);a.models[0].value.subcurves.push_back(1);a.high_water[0]=2;a.high_water[2]=1;a.lines[0].value.archived_bounds.right=192;if(alias==0x21210001||alias==0x21220001){Writer t,ll,p;vector_refs(t,{0,1,2});vector_refs(t,{0});vector_refs(ll,{0});p.section(t.data);p.section(ll.data);l.planes[0].specific=p.data;}}
    if(variant==14){a.subcurves[1].value.vertex_b=-1;a.vertices[3].value.subcurves.clear();}
    if(variant==7)a.subcurves[0].value.control_x=std::numeric_limits<int>::max();
    if(variant==8)a.subcurves[0].value.control_x=a.subcurves[0].value.control_y=0;
    if(variant==9)a.lines[0].value.members[0].selector=-7;
    l.specific=encode_vector_line_archive(a);return d;
}
inline DocumentData mixed_source(bool reverse){auto d=vector_paint_line_fixture(64,0x21200000,0x21120001);if(reverse)std::swap(d.layers[0].planes[0],d.layers[0].planes[1]);return d;}
inline Bytes mixed_expected(bool reverse){const std::string face="1.000 0.000 0.000 setrgbcolor\n4.000 11.531 moveto\n12.000 11.531 lineto\n12.000 3.531 lineto\n4.000 3.531 lineto\n4.000 11.531 lineto\nclosepath\nfill\n\n";const std::string line="0.000 0.000 1.000 setrgbcolor\n1.000 setlinewidth\n4.000 11.531 moveto\n12.000 11.531 lineto\nstroke\n\n";return bytes(header("3.500 3.500 12.531 12.031")+(reverse?line+face:face+line)+"%%EOF\n");}
inline std::string outer(){return "0.000 6.000 moveto\n6.000 6.000 lineto\n6.000 0.000 lineto\n0.000 0.000 lineto\n0.000 6.000 lineto\nclosepath\n";}
inline std::string hole(){return "0.000 6.000 moveto\n0.000 0.000 lineto\n6.000 0.000 lineto\n6.000 6.000 lineto\n0.000 6.000 lineto\nclosepath\n";}
inline Bytes paint_expected(int variant=0){std::string body;
    if(variant==2||variant==4)body="fill\n\n";
    else{body=variant==3?"0.000 0.000 0.000 setrgbcolor\n":"1.000 0.000 0.000 setrgbcolor\n";if(variant!=5){body+=outer();if(variant==1)body+=hole();}body+="fill\n\n";}
    return bytes(header("0.000 0.000 6.000 6.000")+body+"%%EOF\n");
}
inline DocumentData paint_source(int variant=0,int depth=32,unsigned alias=0x22100001){
    auto d=decode_cel(vector_paint_fixture(depth,0x21200000,0,0,variant==2?2:variant==4?4:1));auto& l=d.layers[0];l.common.resolution=72;l.planes[0].family=alias;auto a=decode_vector_paint_archive(l);
    for(auto& v:a.base.vertices){v.value.x=(v.value.x-128)*3/8;v.value.y=(v.value.y-128)*3/8;}a.regions[0].value.outer.archived_bounds={0,0,96,96};
    if(variant==1){a.regions[0].value.holes={0};a.loops[0].value.region=0;}
    if(variant==3)a.faces[0].value.flags=(a.faces[0].value.flags&~15u)|3;
    if(variant==5){a.regions[0].value.outer.members.clear();a.regions[0].value.holes={0};a.loops[0].value.region=0;a.base.models[0].value.targets[1]=-1;}
    l.specific=encode_vector_paint_archive(a);return d;
}
inline DocumentData with_unused_nodes(DocumentData d) {
    auto a = decode_vector_paint_archive(d.layers[0]);
    a.gradnodes.clear();
    for (int id = 0; id < 100000; ++id)
        a.gradnodes.push_back({id, {}, {}});
    a.face_high_water[3] = 99999;
    d.layers[0].specific = encode_vector_paint_archive(a);
    return d;
}
inline DocumentData repeated_line() {
    auto d = line_source();
    auto a = decode_vector_line_archive(d.layers[0]);
    const auto original = a.subcurves.front();
    for (int i = 1; i < 3; ++i) {
        auto segment = original;
        segment.index = i;
        a.subcurves.push_back(segment);
        a.models[0].value.subcurves.push_back(i);
        a.vertices[0].value.subcurves.push_back(i);
        a.vertices[1].value.subcurves.push_back(i);
    }
    a.high_water[2] = 2;
    a.lines[0].value.members.assign(5, {0, 1});
    d.layers[0].specific = encode_vector_line_archive(a);
    return d;
}

inline DocumentData null_start_source(bool reverse){auto d=line_source(reverse?2:0);auto a=decode_vector_line_archive(d.layers[0]);if(reverse)a.subcurves[0].value.vertex_b=-1;else a.subcurves[0].value.vertex_a=-1;d.layers[0].specific=encode_vector_line_archive(a);return d;}

}
