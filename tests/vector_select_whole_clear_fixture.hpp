#pragma once
#include "vector_menu_pure_line_fixture.hpp"
#include "vector_select_fullplane_clear_fixture.hpp"
namespace select_whole_fixture {
using namespace retas;namespace p=pure_clear_research_v2;
inline DocumentData literal(int depth,unsigned alias,bool marked,bool removed,bool scope=true,int warm=-2){auto d=decode_cel(p::fixture(depth,alias,marked?p::Case::PartialMCMark:p::Case::NoMark,removed,0x20800000));d.layers[0].common.flags[3]=0;d.active_plane()->common.flags[3]=scope;if(warm>=-1)d.layers[0].runtime_vector_high_water[5]=warm;if(removed)d.layers[0].runtime_vector_high_water[5]=warm>0?warm:-1;if(removed&&warm>=0){auto graph=decode_vector_paint_archive(d.layers[0]);graph.base.high_water[5]=warm>0?warm:-1;d.layers[0].specific=encode_vector_paint_archive(graph);}return d;}
//Two independent LC records share the Border geometry. Only MC4 is marked;
//retiring LC0 leaves LC1, its physical list order, and MC5/side caches intact.
inline DocumentData two_lines(int depth,unsigned alias,bool removed,bool reverse=false){auto d=literal(depth,alias,true,false);auto a=decode_vector_paint_archive(d.layers[0]);auto second=a.base.lines[0];a.base.lines[0].value.members={{4,1}};a.base.lines[0].value.archived_bounds={55,87,138,106};second.index=1;second.value.members={{5,1}};second.value.archived_bounds={119,87,202,106};a.base.lines.push_back(second);a.base.models[5].value.line=1;a.base.high_water[5]=1;if(removed){a.base.lines.erase(a.base.lines.begin());a.base.models[4].value.line=-1;d.layers[0].runtime_vector_high_water[5]=1;}d.layers[0].specific=encode_vector_paint_archive(a);Writer refs;refs.i32(removed?1:2);if(removed)refs.i32(1);else if(reverse){refs.i32(1);refs.i32(0);}else{refs.i32(0);refs.i32(1);}refs.u8(0xc7);d.active_plane()->specific=refs.data;return d;}
//The two real side Loops remain present, but the shared secondary Loop has
//a NULL parent and is not a Region hole. Native208's unused pending keys can
//hold NULL; neither insertion nor destruction dereferences that Region value.
inline DocumentData null_parent(int depth,unsigned alias,bool removed){auto d=literal(depth,alias,true,removed);auto graph=decode_vector_paint_archive(d.layers[0]);graph.loops[1].value.region=-1;graph.regions[0].value.holes.clear();d.layers[0].specific=encode_vector_paint_archive(graph);return d;}
inline DocumentData unoutlined(int depth,unsigned alias,bool removed){auto d=select_fullplane_fixture::literal(depth,alias,pure_fullplane_fixture::Case::FullCombined,removed,true);auto a=decode_vector_paint_archive(d.layers[0]);a.base.models[4].value.flags|=0x10000u;d.layers[0].specific=encode_vector_paint_archive(a);return d;}
}
