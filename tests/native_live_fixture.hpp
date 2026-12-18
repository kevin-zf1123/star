#pragma once
#include "retas/document.hpp"
namespace retas_test {
//These literals describe already-constructed live post-operation pools. They
//are not files being reopened: retain the authored H and width fields rather
//than applying a second native load to the expected runtime state.
inline retas::DocumentData live_vector_literal(const retas::Bytes& bytes){
    auto result=retas::decode_cel(bytes);retas::Reader r(bytes);r.bytes(4);r.u16();r.section();r.section();auto layers=r.section();const auto count=layers.i32();layers.i32();
    for(int i=0;i<count;++i){const auto family=layers.u32();auto owner=layers.section();auto& layer=result.layers.at(std::size_t(i));
        if(family==0x22100000u||family==0x24400000u||family==0x20000200u||family==0x21200000u||family==0x20800000u||family==0x40004000u||family==0x40002000u){owner.section();layer.specific=owner.section().rest();}}
    return result;
}
}
