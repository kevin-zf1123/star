#pragma once
#include "vector_pure_fullplane_clear_fixture.hpp"
namespace select_fullplane_fixture {
using namespace retas;
namespace f=pure_fullplane_fixture;
//The positional source/want builder emits208 without the212 marking or
//materializer rules. No Clear/Editor/Integrator produces these expected bytes.
inline DocumentData literal(int depth,unsigned alias,f::Case kind,bool after,bool scope=false,bool multiple=false,bool sparse=false,int warm=-2,bool retained=false,bool repeated=false){
    auto d=decode_cel(f::fixture(depth,alias,kind,after,multiple,sparse,warm,0,false,retained,repeated,true));
    d.layers[0].common.flags[3]=0;
    for(auto& p:d.layers[0].planes)if(p.family==0x21110001||p.family==0x21120001)p.common.flags[3]=scope;
    if(warm>=-1)d.layers[0].runtime_vector_high_water[5]=warm;
    //Restore the literal live LC cursor after constructing the decoded fixture.
    if(after&&kind!=f::Case::FullNoSelected&&kind!=f::Case::FullPendingOnly&&!f::line_absent_source(kind)){d.layers[0].runtime_vector_high_water[5]=warm>=-1?warm:multiple?(sparse?83:1):(sparse?47:-1);auto graph=decode_vector_paint_archive(d.layers[0]);graph.base.high_water[5]=*d.layers[0].runtime_vector_high_water[5];d.layers[0].specific=encode_vector_paint_archive(graph);}
    return d;
}
}
