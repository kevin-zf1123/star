#pragma once
// Generated independent ASM/math fixtures: SamplingON levels1/4/20, pressure
// OFF/ON, intervals1/15/1000, Circle/Square. No production edit/render/encoder
// produced wanted files. Transparent WHITE RGB is part of each exact literal.
#include "retas/document.hpp"
#include "vector_brush_image_fixture.hpp"
#include <filesystem>
#include <fstream>
#include <iterator>
namespace brsh_sampling_oracle {
inline retas::Bytes named(const std::string& name){const auto path=std::filesystem::path(__FILE__).parent_path()/"fixtures"/"vector_brush_sampling"/name;std::ifstream stream(path,std::ios::binary);if(!stream)throw std::runtime_error("Missing Brush pressure golden: "+path.string());return retas::Bytes(std::istreambuf_iterator<char>(stream),{});}
inline std::string profile(int depth,unsigned family,unsigned child){return ".d"+std::to_string(depth)+(family==0x21200000?"-paint":"-select")+(child==0x22100001?"-paint1.cel":"-paint2.cel");}
inline std::string stem(int pressure,int interval,int pattern){return "p"+std::to_string(pressure)+"-i"+std::to_string(interval)+(pattern?"-circle":"-square");}
inline retas::Bytes bytes(int pressure,int interval,int pattern,const std::string& suffix){return named(stem(pressure,interval,pattern)+suffix);}
inline retas::DocumentData input(int depth,unsigned family,unsigned child){return retas::decode_cel(named("initial"+profile(depth,family,child)));}
inline retas::Bytes cel(int pressure,int interval,int pattern,int depth,unsigned family,unsigned child){return retas_test::brush_current_preview(bytes(pressure,interval,pattern,profile(depth,family,child)));}
inline retas::Layer work(int pressure,int interval,int pattern){const auto document=cel(pressure,interval,pattern,32,0x21200000,0x22100001);retas::Reader source(document);(void)source.bytes(4);(void)source.u16();(void)source.section();const auto base=source.section().rest();retas::Writer layers;layers.i32(1);layers.i32(0);layers.raw(bytes(pressure,interval,pattern,".work.layer.bin"));retas::Writer wrapper;wrapper.raw(retas::ascii("CCEL"));wrapper.u16(0x100);wrapper.section({});wrapper.section(base);wrapper.section(layers.data);return retas::decode_cel(wrapper.data).layers.at(0);}
inline retas::Pixel pixel(const retas::Bytes& rgba,int x,int y,int depth){const auto offset=std::size_t(y*32+x)*(depth==32?4:8);if(depth==32)return retas::Pixel::rgba8(rgba.at(offset),rgba.at(offset+1),rgba.at(offset+2),rgba.at(offset+3));const auto word=[&](std::size_t n){return std::uint16_t(rgba.at(offset+n)|unsigned(rgba.at(offset+n+1))<<8);};return {word(0),word(2),word(4),word(6)};}
inline retas::VectorBounds context(int pressure,int interval){return {96,96,!pressure&&interval==1?161:157,157};}
}
