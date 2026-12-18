#pragma once
#include "retas/vector_face_archive.hpp"
namespace retas_test {
inline retas::DocumentData airbrush_fixture(int count=2,int cell=2,int height=2,int depth=32,int gap=0){
    using namespace retas;auto d=make_document(count*(cell+gap),height,depth,144);auto& owner=d.layers[0];owner.family=0x21200000;
    VectorPaintArchive a;a.base.high_water.fill(-1);a.face_high_water.fill(-1);a.border.common=owner.common;a.border.common.width=a.border.common.height=a.border.common.depth=0;a.border.common.resolution=2304;
    a.regions={{0,{{{},0,{},{}},{},{}},{}}};a.border.regions={0};
    for(int r=0;r<count;++r){const int x=r*(cell+gap)*16,start=r*4,region=r+1;const std::array<VectorFaceVertex,4> points{{{x,0},{x+cell*16,0},{x+cell*16,height*16},{x,height*16}}};
        for(int i=0;i<4;++i){const int id=start+i,next=start+(i+1)%4;a.base.vertices.push_back({id,{points[i].x,points[i].y,{id,start+(i+3)%4}},{}});a.base.subcurves.push_back({id,{id,next,(points[i].x+points[(i+1)%4].x)/2,(points[i].y+points[(i+1)%4].y)/2,r,{}},{}});a.border.vertices.push_back(id);}
        const VectorBounds bounds{x,0,x+cell*16+1,height*16+1};VectorModelCurve m;m.flags=3;m.line=-1;m.subcurves={start,start+1,start+2,start+3};m.target_kinds={0,1};m.targets={r,region};m.crosspoints={-1,-1};m.scalars={bounds.left,bounds.top,bounds.right,bounds.bottom,0,0,0,0};a.base.models.push_back({r,m,{}});a.border.models.push_back(r);
        a.loops.push_back({r,{{{r,0}},0,bounds,{}},{}});a.regions[0].value.holes.push_back(r);a.regions.push_back({region,{{{{r,1}},region,bounds,{}},{},{r}},{}});a.border.regions.push_back(region);a.faces.push_back({r,{region,1,r%2?0xffffffff00000000ull:0xffff00000000ffffull,-1},{}});
    }
    a.base.high_water={count*4-1,-1,count*4-1,count-1,-1,-1};a.face_high_water={count-1,count,count-1,-1,-1,-1};
    Plane p;p.family=0x22100001;p.common=a.border.common;Writer lists;lists.i32(count);for(int i=0;i<count;++i)lists.i32(i);lists.i32(0);lists.i32(0);p.specific=lists.data;owner.planes={p};store_vector_paint_archive(owner,a);return d;
}
}
