#include "../../src/studio/project/transform_art.hpp"
#include "retas/brush/dga.hpp"
#include "retas/brush/engine.hpp"
#include "retas/layer_plane.hpp"
#include "retas/studio/gesture.hpp"
#include "retas/studio/render.hpp"
#include "retas/studio/session.hpp"
#include "support.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <numbers>

using namespace retas;
using namespace retas::studio;
namespace {
using P=ContinuousViewPoint;
using Handle=TransformBox::Handle;
void check_point(P p,P q,const char* text){
    // Native coordinates lie on a grid of sixteenths.
    require(std::lround(16*p.x)==std::lround(16*q.x) && std::lround(16*p.y)==std::lround(16*q.y),text);
}
using BoxMode=TransformBox::Mode;
void handles() {
    auto original=TransformBox::rectangle(10, 20, 80, 60);
    Quadrilateral target{{{5,9},{108,21},{74,93},{20,87}}};
    auto h=Homography::between(original.corners,target);
    for (int i=0;i<4;++i) {
        check_point(h.map(original.corners[i]),target[i],"corner did not reach destination");
        check_point(h.inverse().map(target[i]),original.corners[i],"inverse corner mismatch");
        auto corner=original.drag(Handle(i),original.corners[i],target[i],{},BoxMode::Points).value();
        for(int j=0;j<4;++j)
            require(corner.corners[j]==(j==i?target[i]:original.corners[j]),"moving one corner changed a neighbor");
        auto edge=original.drag(Handle(i+4),{10,20},{12,24},{},BoxMode::Points).value();
        for(int j=0;j<4;++j) {
            auto v=original.corners[j];
            if(i==j || (i+1)%4==j) {v.x+=2;v.y+=4;}
            require(edge.corners[j]==v,"edge handles must move exactly two adjacent corners");
        }
    }
    // The intersection of both projected diagonals must be the transformed
    // pivot. An affine mesh split that ignores W fails on this trapezoid.
    auto p=h.map(original.pivot);
    auto side=[&](P a,P b){return (p.x-a.x)*(b.y-a.y)-(p.y-a.y)*(b.x-a.x);};
    require(std::lround(side(target[0],target[2]))==0 && std::lround(side(target[1],target[3]))==0,
            "projective center left the diagonals");
    require(!original.drag(Handle::TopLeft,{10,20},{92,82},{},BoxMode::Points) &&
            !original.drag(Handle::Top,{10,20},{10,80},{},BoxMode::Points),"accepted a folded or collapsed box");
    auto rotated=original.drag(Handle::Rotate,{50,0},{100,50},{}).value();
    check_point(rotated.content.map({50,0}),{100,50},"blue handle failed to rotate the artwork");
    auto moved=rotated.drag(Handle::Translate,{15,34},{24,25},{},BoxMode::Scale,true).value();
    require(moved.content==rotated.content && moved.pivot==P{59,41},"frame-only move changed content or lost pivot");
    require(!original.drag(Handle::Right,{90,50},{10,50},{}) &&
            !original.drag(Handle::Top,{50,20},{50,85},{}),"scale crossed the opposite side");
    auto midpoint = [](P a,P b){return P{(a.x+b.x)/2,(a.y+b.y)/2};};
    auto frame=original.drag(Handle::TopLeft,original.corners[0],target[0],{},BoxMode::Points).value();
    for (const auto& source:{original,rotated,frame}) {
        for (unsigned i=0;i<8;++i) {
            auto grip=[&](unsigned k){
                auto a=source.corners[k%4],b=source.corners[(k+1)%4];
                return i<4 ? a : midpoint(a,b);
            };
            auto fixed=grip(i+2), moving=grip(i);
            auto scale=source.drag(Handle(i),moving,midpoint(fixed,moving),{}).value();
            for (unsigned j=0;j<4;++j) {
                auto expected=midpoint(fixed,source.corners[j]);
                check_point(scale.corners[j],expected,"scale did not preserve the whole frame");
                check_point(scale.content.map(original.corners[j]),expected,"content and frame scaled differently");
            }
        }
    }
    const auto center=original.pivot;
    auto detached=original.drag(Handle::Pivot,center,{51,52},{}).value();
    require(detached.corners==original.corners && detached.pivot==P{51,52} &&
            detached.content==original.content,"selection pivot dragged the outer frame");
    auto proxy=original.drag(Handle::Pivot,center,{51,52},{},BoxMode::LightTable).value();
    require(proxy.corners[0]==P{11,22} && proxy.pivot==P{51,52} && proxy.content==original.content,
            "light proxy pivot lost the frame or moved artwork");
    auto circle=proxy.drag(Handle::RadialScale,{51,2},{81,92},{},BoxMode::LightTable).value();
    require(circle.content==proxy.content && circle.pivot==proxy.pivot,
            "dragging around a resize ring changed scale at the same radius");
    auto expanded=proxy.drag(Handle::RadialScale,{51,2},{111,132},{},BoxMode::LightTable).value();
    require(expanded.content.m[0]==2 && expanded.content.m[4]==2 && expanded.content.m[1]==0 &&
            expanded.content.map(proxy.pivot)==proxy.pivot,"radius ratio moved or rotated the light table");
    auto rim=expanded.drag(Handle::Rotate,{51,2},{101,52},{},BoxMode::LightTable).value();
    check_point(rim.content.map({51,27}),{101,52},"rotation and scale used different pivots");
    require(!proxy.drag(Handle::RadialScale,{51,2},proxy.pivot,{},BoxMode::LightTable) &&
            !proxy.drag(Handle::RadialScale,proxy.pivot,{51,2},{},BoxMode::LightTable),
            "zero radius accepted");
    for (int i=0;i<8;++i) {
        const auto a=proxy.corners[i%4], b=proxy.corners[(i+1)%4];
        const auto handle=i<4 ? a : midpoint(a,b);
        auto scale=proxy.drag(Handle(i),handle,midpoint(proxy.pivot,handle),{},BoxMode::LightTable).value();
        require(scale.pivot==proxy.pivot && scale.content.m[0]==.5 && scale.content.m[4]==.5 &&
                !scale.content.m[6] && !scale.content.m[7],"light handle stretched or distorted the reference");
        for(int j=0;j<4;++j) check_point(scale.corners[j],midpoint(proxy.pivot,proxy.corners[j]),
                                         "light frame no longer centered on pivot");
    }
    auto diamond=std::make_shared<BinaryMask>(60,60);
    for(int i=0;i<21;++i)for(int j=0;j<21;++j)
        if(std::abs(i-10)+std::abs(j-10)<=10)diamond->set(6+i,8+j);
    RegionSelection selected{SelectionLayerState::Mask,{6,8,21,21},{1,3},diamond,{60,60}};
    auto hull=TransformBox::outline(selected);
    auto box=TransformBox::rectangle(7,11,21,21);
    auto fitted=box.drag(Handle::Orient,{17.5,32},{7,32},hull).value();
    require(fitted.content==Homography{} && fitted.pivot==box.pivot,"orange handle moved the drawing");
    require(std::hypot(fitted.corners[1].x-fitted.corners[0].x,fitted.corners[1].y-fitted.corners[0].y)<21,
            "orange handle only rotated the old bounding box");
    auto to_uv=Homography::unit_to(fitted.corners).inverse();
    for(auto vertex:hull){
        auto q=to_uv.map(vertex);
        require(std::lround(q.x*21)>=0 && std::lround(q.x*21)<=21 &&
                std::lround(q.y*21)>=0 && std::lround(q.y*21)<=21,"rotated frame cropped the selection");
    }
}
void bitmap() {
    for(int depth:{32,64,1}) {
        auto d=make_document(72,52,depth==1?32:depth);
        auto& owner=d.layers.front();
        owner.common.x=2;owner.common.y=3;
        if(depth==1){
            owner.family=0x14002000;owner.common.depth=1;
            owner.planes={make_plane(owner,0x11210001)};
        }
        auto& source=*d.active_plane()->raster;
        if(depth==1) {
            auto& tile=source.tiles[{0,0}];
            tile=std::make_shared<Bytes>(source.tile_bytes(),0);
            for(int y=0;y<8;++y)(*tile)[(7*8+y)*32+7]=255;
        }else{
            source.set_pixel(7,7,Pixel::rgba8(207,88,5));
            source.set_pixel(22,19,Pixel::rgba8(67,88,77));
        }
        Document doc(std::move(d));
        auto area=rectangle_selection({8,8,6,6},{},{72,52});
        doc.set_region_selection(area);
        auto before=*doc.data.active_plane()->raster;
        auto moved=transform_art(doc.data,area,Homography::translate(7,4));
        require(moved.changed && moved.selection.contains_document(16,14) &&
                 !moved.selection.contains_document(9,10),"selection did not move with raster");
        publish_transform(doc,std::move(moved),"move");
        auto mask=doc.region_selection.mask;
        const int pitch=depth==1?8:1;
        auto& result=*doc.data.active_plane()->raster;
        require(!result.pixel(7*pitch,7*pitch).a && result.pixel(14*pitch,11*pitch).a==65535 &&
                result.pixel(22*pitch,19*pitch)==before.pixel(22*pitch,19*pitch),"wrong raster samples moved");
        doc.undo();
        require(doc.data.active_plane()->raster->same_pixels(before) && doc.region_selection.contains_document(9,10),
                "raster undo did not restore selection and pixels");
        doc.redo();
        require(doc.region_selection.contains_document(16,14),"raster redo lost mask");
    }
}
void lines(){
    auto p=Project::create(160,120,144,1);
    auto& doc=*p.active().document;
    StrokeOptions s; s.tool=Tool::Pen;
    s.pen.pressure=false; s.pen.sampling=false; s.pen.width_px=2;
    Gesture g(p,s,{{8,40},1});
    g.append({{8,40},1});
    g.append({{15,40},1});
    g.append({{78,40},1});
    require(g.finish({{130,40},1}),"stroke");
    const auto baseline=brush::drawing_strokes(doc.data.layers.front(),doc.data.layers.front().current_plane);
    require(baseline.size()==1 && baseline.front().spans.front().x0 <45*16 &&
            baseline.front().spans.back().x1>83*16,"fixture does not cross both edges");
    auto area=rectangle_selection({45,10,38,50},{},{160,120});
    doc.set_region_selection(area);
    const auto original=doc.data.layers.front().specific;
    auto moved=transform_art(doc.data,area,Homography::translate(0,45));
    require(moved.changed && original==doc.data.layers.front().specific, "live source changed before accept");
    publish_transform(doc,std::move(moved),"Move");
    auto check=[&](const auto& data){
        auto& owner=data.layers.at(data.current_layer);
        auto ink=brush::drawing_strokes(owner,owner.current_plane);
        require(ink.size()==3,"crossing line was not cut into three editable runs");
        unsigned inside{};
        for (auto& line:ink) {
            auto a=line.spans.front().x0/16.,b=line.spans.back().x1/16.;
            auto at=line.spans.front().y0/16.;
            if (at==85){require(a==45 && b==83,"moved the wrong vector interval");++inside;}
            else require(at==40 && (b<=45 || a>=83),"outside piece moved");
        }
        require(inside==1,"selection moved more than once");
    };
    check(doc.data);
    auto saved=decode_cel(encode_cel(doc.data,SavePolicy::LegacyCanonical,false));
    check(saved);
    doc.undo();
    require(doc.data.layers.front().specific==original && doc.region_selection.document_bounds()==area.bounds,
            "DGA undo did not restore source graph and selection");
    doc.redo();
    check(doc.data);
    std::stop_source stop; stop.request_stop();
    refused([&]{transform_art(doc.data,area,Homography::translate(1,1),stop.get_token());},
            "cancelled transform succeeded");
}
void table(const fs::path& settings) {
    auto p=Project::create(80,60,144,3);
    const std::array ids{p.drawings()[1].id,p.drawings()[2].id};
    p.reference(ids,ReferenceScope::Drawing);
    auto refs=p.references(ReferenceScope::Drawing);
    auto start=refs;
    auto box=TransformBox::rectangle(3,5,55,34);
    // Keep reading perspective placements saved in older sessions.
    auto changed=box.drag(Handle::TopLeft,{3,5},{7,10},{},BoxMode::Points).value();
    for(auto& r:refs) r=r.transformed(changed.content);
    auto invalid=refs;invalid.back().warp.m.fill(0.);
    refused([&]{p.configure_references(invalid);},"singular group accepted");
    require(p.references(ReferenceScope::Drawing)==start,"partial group publication");
    require(p.configure_references(refs),"group edit not applied");
    auto version=SessionArchive::save(p,{},settings,false).get();
    require(version.error.empty() && SessionArchive::finish(p,version),"save reference geometry");
    auto reopened=SessionArchive::read(settings);
    auto restored=reopened.project.references(ReferenceScope::Drawing);
    require(restored.size()==2 && restored.front().matrix()==refs.front().matrix(),"reference map lost in recovery");
    std::vector<PreviewPixel> pixels(80*60),sheet(80*60);
    sheet[19*80+27]={100,30,55,255};
    ReferenceView ref{80,60,sheet};
    ref.warp={{1,0,5,0,1,3, 0,0,1}};
    ref.options.effective_opacity_percent=100;
    ref.high_quality=false;
    layer_references(pixels,{0,0,80,60},std::span(&ref,1));
    require(pixels[22*80+32].a && !pixels[19*80+27].a,"CPU composite ignored the reference projection");
}
}
int main()try {
    Temporary t;
    handles();
    bitmap();
    lines();
    table(t.path/"project.msgpack");
    std::cout<<"Perspective handles, correction samples, vector cuts and light table passed\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
