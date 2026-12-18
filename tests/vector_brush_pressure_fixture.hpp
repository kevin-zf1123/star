#pragma once
// Generated independent ASM/math fixtures: size pressure, hard100, SamplingOFF,
// five intervals and two integer patterns. No production edit/render/encoder
// produced wanted files. Transparent WHITE RGB is part of each exact literal.
#include "retas/document.hpp"
#include "vector_brush_image_fixture.hpp"
#include <filesystem>
#include <fstream>
#include <iterator>
namespace brsh_pressure_oracle {
inline retas::Bytes named(const std::string& name){const auto path=std::filesystem::path(__FILE__).parent_path()/"fixtures"/"vector_brush_pressure"/name;std::ifstream stream(path,std::ios::binary);if(!stream)throw std::runtime_error("Missing Brush pressure golden: "+path.string());return retas::Bytes(std::istreambuf_iterator<char>(stream),{});}
inline std::string profile(int depth,unsigned family,unsigned child){return ".d"+std::to_string(depth)+(family==0x21200000?"-paint":"-select")+(child==0x22100001?"-paint1.cel":"-paint2.cel");}
inline retas::Bytes bytes(int interval,int pattern,const std::string& suffix){return named("i"+std::to_string(interval)+(pattern?"-circle":"-square")+suffix);}
inline retas::DocumentData input(int depth,unsigned family,unsigned child){return retas::decode_cel(named("initial"+profile(depth,family,child)));}
inline retas::Bytes cel(int interval,int pattern,int depth,unsigned family,unsigned child){return retas_test::brush_current_preview(bytes(interval,pattern,profile(depth,family,child)));}
inline retas::Layer work(int interval,int pattern){const auto document=cel(interval,pattern,32,0x21200000,0x22100001);retas::Reader source(document);(void)source.bytes(4);(void)source.u16();(void)source.section();const auto base=source.section().rest();retas::Writer layers;layers.i32(1);layers.i32(0);layers.raw(bytes(interval,pattern,".work.layer.bin"));retas::Writer wrapper;wrapper.raw(retas::ascii("CCEL"));wrapper.u16(0x100);wrapper.section({});wrapper.section(base);wrapper.section(layers.data);return retas::decode_cel(wrapper.data).layers.at(0);}
inline retas::Pixel pixel(const retas::Bytes& rgba,int x,int y,int depth){const auto offset=std::size_t(y*32+x)*(depth==32?4:8);if(depth==32)return retas::Pixel::rgba8(rgba.at(offset),rgba.at(offset+1),rgba.at(offset+2),rgba.at(offset+3));const auto word=[&](std::size_t n){return std::uint16_t(rgba.at(offset+n)|unsigned(rgba.at(offset+n+1))<<8);};return {word(0),word(2),word(4),word(6)};}
struct Context {int interval,pattern;retas::VectorBounds bounds;};
inline constexpr std::array<Context,10> contexts{{{1,0, {96,96,261,157}},{1,1, {96,96,259,157}},{15,0, {96,96,261,157}},{15,1, {96,96,259,157}},{25,0, {96,96,261,157}},{25,1, {96,96,259,157}},{100,0, {96,96,261,157}},{100,1, {96,96,259,157}},{1000,0, {96,96,157,157}},{1000,1, {96,96,157,157}}}};
inline retas::VectorBounds context(int interval,int pattern){for(const auto& q:contexts)if(q.interval==interval&&q.pattern==pattern)return q.bounds;throw std::logic_error("Unknown pressure fixture");}
}
