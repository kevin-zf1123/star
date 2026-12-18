#pragma once
// Independent native-derived PatternDraw, contour, closure, copy and AA2
// goldens: genuine client5, width4, interval1/25/100/1000, hard100, no pressure.
// Each file is a complete literal from the separate primitive-math oracle;
// no production mask, trace, edit/copy, render or CEL encoder made the goldens.
// For this gesture i25 == i1 and i1000 == i100, including complete CELs.
#include "retas/document.hpp"
#include "vector_brush_image_fixture.hpp"
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
namespace brsh_interval_oracle {
inline retas::Bytes bytes(int interval,int pattern,const std::string& suffix){
    const auto key=std::string(interval<100?"i1":"i100")+(pattern?"-circle":"-square");
    const auto path=std::filesystem::path(__FILE__).parent_path()/"fixtures"/"vector_brush_interval"/(key+suffix);
    std::ifstream stream(path,std::ios::binary);if(!stream)throw std::runtime_error("Missing Brush interval golden: "+path.string());
    return retas::Bytes(std::istreambuf_iterator<char>(stream),{});
}
inline retas::Bytes cel(int interval,int pattern,int depth,unsigned family,unsigned child){
    return retas_test::brush_current_preview(bytes(interval,pattern,".d"+std::to_string(depth)+(family==0x21200000?"-paint":"-select")+(child==0x22100001?"-paint1.cel":"-paint2.cel")));
}
inline retas::Layer work(int interval,int pattern){
    const auto document=cel(interval,pattern,32,0x21200000,0x22100001);retas::Reader source(document);(void)source.bytes(4);(void)source.u16();(void)source.section();const auto base=source.section().rest();
    retas::Writer layers;layers.i32(1);layers.i32(0);layers.raw(bytes(interval,pattern,".work.layer.bin"));retas::Writer wrapper;wrapper.raw(retas::ascii("CCEL"));wrapper.u16(0x100);wrapper.section({});wrapper.section(base);wrapper.section(layers.data);
    return retas::decode_cel(wrapper.data).layers.at(0);
}
inline retas::Pixel pixel(const retas::Bytes& rgba,int x,int y,int depth){
    const auto offset=std::size_t(y*32+x)*(depth==32?4:8);
    // The primitive file represents uncovered pixels as zero RGBA. The
    // existing Raster consumer represents its absent backing as Pixel{}
    // (white RGB, alpha0); this is separate from covered AA2 color values.
    if(depth==32?!rgba.at(offset+3):!(rgba.at(offset+6)||rgba.at(offset+7)))return {};
    if(depth==32)return retas::Pixel::rgba8(rgba.at(offset),rgba.at(offset+1),rgba.at(offset+2),rgba.at(offset+3));
    const auto word=[&](std::size_t n){return std::uint16_t(rgba.at(offset+n)|unsigned(rgba.at(offset+n+1))<<8);};
    return {word(0),word(2),word(4),word(6)};
}
}
