#pragma once
#include "vector_raw_fixture.hpp"
#include "vector_pure_marked_trim_fixture.hpp"
#include "vector_select_fullplane_clear_fixture.hpp"
namespace select_trim_fixture {
using namespace retas;namespace t=pure_marked_trim_fixture;
inline DocumentData literal(t::Settings settings,bool after,bool scope=true,bool orphan=false,bool unoutlined=false){auto d=after?retas_test::raw_vector_fixture::live_document(t::fixture(settings,true)):decode_cel(t::fixture(settings,false));auto& owner=d.layers[0];owner.family=0x20800000;owner.common.flags[0]=1;owner.common.flags[3]=0;d.active_plane()->common.flags[0]=1;d.active_plane()->common.flags[3]=scope;if(settings.warm){owner.runtime_vector_high_water[4]=8;owner.runtime_vector_high_water[5]=8;}if(after&&settings.marks){const auto h=t::high_water(settings,true);owner.runtime_vector_high_water[5]=h[5];if(!settings.crosspoints&&!t::endpoints(settings).empty())owner.runtime_vector_high_water[4]=h[4];}if(orphan||unoutlined){auto a=decode_vector_paint_archive(owner);if(orphan){a.loops[1].value.region=-1;a.regions[0].value.holes.clear();}if(unoutlined)for(auto& m:a.base.models)if(m.index>=4)m.value.flags&=~0x40u;owner.specific=encode_vector_paint_archive(a);}return d;}
inline RegionSelection actual(int state){if(!state)return {};if(state==2)return rectangle_selection({14,14,1,1});auto mask=std::make_shared<BinaryMask>(16,16);mask->set(15,15);return {SelectionLayerState(state),{14,14,1,1},{},std::move(mask),{16,16}};}
}
