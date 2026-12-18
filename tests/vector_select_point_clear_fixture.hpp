#pragma once
#include "vector_select_whole_clear_fixture.hpp"
#include "vector_pure_contained_clear_fixture.hpp"
#include "vector_pure_point_state_fixture.hpp"
#include "vector_pure_point_rectangle_fixture.hpp"
namespace select_point_fixture {
using namespace retas;namespace p=pure_clear_research_v2;namespace c=pure_contained_fixture;namespace carried=pure_clear_point_state_public16_fixture;
inline void generic(DocumentData& d){d.layers[0].family=0x20800000;d.layers[0].common.flags[0]=1;d.layers[0].common.flags[3]=0;d.active_plane()->common.flags[0]=1;d.active_plane()->common.flags[3]=0;}
inline DocumentData literal(int depth,unsigned alias,bool marked,bool removed){auto d=select_whole_fixture::literal(depth,alias,marked,removed,false);generic(d);return d;}
inline RegionSelection mask(bool hit,int state=3,bool failed_clip=false){RegionSelection s;s.state=SelectionLayerState(state);s.carrier_size={16,16};s.bounds=failed_clip?Rect{14,14,1,1}:Rect{3,5,11,3};s.mask=std::make_shared<const BinaryMask>(p::actual_mask(hit));return s;}
inline DocumentData whole_variant(int depth,unsigned alias,bool after,bool null_parent){auto d=null_parent?select_whole_fixture::null_parent(depth,alias,after):select_whole_fixture::unoutlined(depth,alias,after);generic(d);return d;}
//After literals describe live release cursors; decoding their file first rebuilds occupied H.
inline DocumentData contained(int depth,unsigned alias,c::Case kind,bool after,c::Options o={}){auto d=decode_cel(c::fixture(depth,alias,kind,after,o));generic(d);if(o.warm)d.layers[0].runtime_vector_high_water[5]=o.sparse?90:8;if(after&&c::hit(kind)){d.layers[0].runtime_vector_high_water[5]=c::wire_h(kind,true,o)[5];auto graph=decode_vector_paint_archive(d.layers[0]);graph.base.high_water[5]=*d.layers[0].runtime_vector_high_water[5];d.layers[0].specific=encode_vector_paint_archive(graph);}return d;}
inline DocumentData carried_state(int depth,unsigned alias,bool after){auto d=decode_cel(after?carried::want(depth,alias):carried::source(depth,alias));generic(d);if(after)for(auto [slot,value]:std::array<std::pair<unsigned,int>,4>{{{0,7},{2,7},{3,7},{4,1}}})d.layers[0].runtime_vector_high_water[slot]=value;return d;}
inline DocumentData rectangle(int depth,unsigned alias,bool after){auto source=known_point_oracle::paint_source(depth,0x20800000,alias);generic(source);if(!after)return source;auto wanted=known_point_oracle::paint_partial_expected(source);for(auto [slot,value]:std::array<std::pair<unsigned,int>,5>{{{0,5},{2,6},{3,3},{4,3},{5,1}}})wanted.layers[0].runtime_vector_high_water[slot]=value;return wanted;}
}
