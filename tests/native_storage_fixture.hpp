#pragma once
#include "retas/document.hpp"

namespace retas_test {
inline retas::Bytes raw_offscreen(const retas::Raster& raster){
    using namespace retas;
    Writer header,outer;header.u16(0x100);header.u32(raster.width);header.u32(raster.height);header.u32(raster.depth);header.f64(raster.resolution);
    const int columns=(raster.width+255)/256,rows=(raster.height+255)/256;
    header.u32(raster.tiles.empty()?0:columns*rows);header.u8(raster.color_order);header.u8(0xe1);outer.section(header.data);
    if(!raster.tiles.empty()){
        Writer extent,blocks;extent.i32(0);extent.i32(0);extent.i32(raster.width);extent.i32(raster.height);extent.u8(0);extent.u8(0xe2);outer.section(extent.data);
        for(int y=0;y<rows;++y)for(int x=0;x<columns;++x){const auto it=raster.tiles.find({x,y});blocks.u8(it!=raster.tiles.end());if(it!=raster.tiles.end()){blocks.u32(std::uint32_t(it->second->size()));blocks.raw(*it->second);}}
        blocks.u8(0xe3);outer.section(blocks.data);
    }
    outer.u8(0xe4);Writer result;result.section(outer.data);return result.data;
}
inline retas::Bytes raw_cel(const retas::Raster& raster){
    using namespace retas;
    const auto length=[](Writer& w,double value){w.f64(value);w.i32(0);w.f64(144);};
    const auto common=[&]{Writer w;w.i32(raster.width);w.i32(raster.height);w.i32(raster.depth);w.f64(raster.resolution);w.string(Bytes{'x'});for(int v:{0,1,1,0,0})w.i32(v);w.u64(0);w.i32(0);w.i32(0);length(w,0);length(w,0);w.i32(100);w.i32(1);w.i32(1);w.u8(0xa1);return w.data;};
    Writer base;length(base,raster.width);length(base,raster.height);base.i32(3);for(int n=2;n<14;++n)length(base,n);base.f64(100);length(base,14);length(base,15);base.f64(144);base.f64(72);base.i32(17);base.u8(0xa2);
    auto body=raw_offscreen(raster);body.push_back(0xa3);Writer plane;plane.section(common());plane.section(body);plane.u8(0xa4);
    Writer planes;planes.i32(1);planes.i32(0);planes.u32(0x10000001);planes.section(plane.data);planes.u8(0xa5);
    Writer layer;layer.section(common());layer.section(Bytes{0xa6});layer.section(planes.data);layer.u8(0xa7);
    Writer layers;layers.i32(1);layers.i32(0);layers.u32(0x10000100);layers.section(layer.data);layers.u8(0xa8);
    Writer file;file.raw(Bytes{'C','C','E','L'});file.u16(0x100);file.section(Bytes{0xa9});file.section(base.data);file.section(layers.data);file.u8(0xaa);return file.data;
}
}
