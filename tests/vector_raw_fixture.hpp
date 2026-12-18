#pragma once
#include "retas/document.hpp"
namespace retas_test::raw_vector_fixture {
using namespace retas;
inline void length(Writer& w,Length v){w.f64(v.value);w.i32(v.unit);w.f64(v.reference);}
inline Bytes common(const CommonElement& c){Writer w;w.i32(c.width);w.i32(c.height);w.i32(c.depth);w.f64(c.resolution);w.string(c.name);for(int n:c.flags)w.i32(n);w.u64(c.color);w.i32(c.x);w.i32(c.y);for(auto v:c.position)length(w,v);w.i32(c.opacity);w.i32(c.opacity_mode);w.i32(c.field_14);w.raw(c.suffix);return w.data;}
//An independent framing writer constructs source files without invoking the
//production canonical encoder or its load adapter.
inline Bytes wire(const DocumentData& d){Writer base;for(int i=0;i<2;++i)length(base,d.base.lengths[i]);base.i32(d.base.frame_mode);for(int i=2;i<14;++i)length(base,d.base.lengths[i]);base.f64(d.base.scale);for(int i=14;i<16;++i)length(base,d.base.lengths[i]);base.f64(d.base.dpi);base.f64(d.base.dialog_dpi);base.i32(d.base.flags);base.raw(d.base.suffix);
    Writer layers;layers.i32(int(d.layers.size()));layers.i32(d.current_layer);for(const auto& l:d.layers){Writer owner,planes;owner.section(common(l.common));owner.section(l.specific);planes.i32(int(l.planes.size()));planes.i32(l.current_plane);for(const auto& p:l.planes){Writer child;child.section(common(p.common));child.section(p.specific);child.raw(p.suffix);planes.u32(p.family);planes.section(child.data);}planes.raw(l.plane_suffix);owner.section(planes.data);owner.raw(l.suffix);layers.u32(l.family);layers.section(owner.data);}layers.raw(d.layer_suffix);Writer w;w.raw(ascii(d.dga?"CDGA":"CCEL"));w.u16(d.version);w.section(d.preview);w.section(base.data);w.section(layers.data);w.raw(d.trailing);return w.data;}
// Preserve the authored live pool state while using the decoder for the CEL shell.
inline DocumentData live_document(const Bytes& bytes) {
    auto document=decode_cel(bytes);
    Reader file(bytes);file.take(6);file.section();file.section();auto owners=file.section();
    const int count=owners.i32();owners.i32();
    if(count!=int(document.layers.size()))throw std::runtime_error("Fixture owner count mismatch");
    for(auto& owner:document.layers){owners.u32();auto body=owners.section();body.section();owner.specific=body.section().rest();}
    return document;
}
}
