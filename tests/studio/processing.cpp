#include "retas/studio/stroke_queue.hpp"
#include "../../src/studio/project/stroke_surface.hpp"
#include "../../src/tools/process_geometry.hpp"
#include "../../src/tools/closed_fill.hpp"
#include "../../src/tools/gradient.hpp"
#include "../../src/tools/layer_actions.hpp"
#include "../../src/studio/project/transform_art.hpp"
#include "../../src/tools/warp_stroke.hpp"
#include "../../src/canvas/stroke_projection.hpp"
#include "../../src/canvas/parallel.hpp"
#include "../../src/tools/vector/vector_sweep.hpp"
#include "../../src/tools/brush/reference.hpp"
#include "retas/brush/archive.hpp"
#include "retas/brush/dga.hpp"
#include "retas/brush/pressure.hpp"
#include "retas/brush/engine.hpp"
#include "retas/layer_plane.hpp"
#include "retas/retas_resources.hpp"
#include "retas/stylos_vector_layer.hpp"
#include "support.hpp"
#include <iomanip>
#include <thread>
#include <algorithm>
#include <iostream>
#include <set>
#include <cmath>

using namespace retas;
using namespace retas::studio;
using namespace std::chrono_literals;
namespace {
StrokeOptions options(std::string_view id) {
    auto* entry=recipe(id);
    require(entry!=nullptr,"missing input/output pair");
    StrokeOptions o;
    o.tool=entry->tool;
    o.process=ProcessSettings::from(*entry);
    o.color=0xffff00000000ffffull;
    o.secondary_color=0xffffffff00000000ull;
    o.pen.input_platform=desktop_input_platform;
    o.ink_title=entry->title;
    return o;
}
StrokeQueue::Update edit(Project& p,StrokeOptions o,std::vector<ToolPoint> path,bool geometry=true) {
    StrokeQueue q;
    auto packet=[](auto v){return VectorBrushStrokeSample{{v.x,v.y},v.pressure};};
    if (geometry)o.input_path=std::make_shared<const std::vector<ToolPoint>>(path);
    auto stroke=q.begin(p,o,packet(path.front()),{},"Tool");
    if (!geometry)for(std::size_t k=1;k+1<path.size();++k)stroke->feed(packet(path[k]));
    stroke->end(packet(path.back()));
    const auto deadline=std::chrono::steady_clock::now()+20s;
    while(std::chrono::steady_clock::now()<deadline) {
        if(auto update=stroke->poll(p);update&&update->complete)return std::move(*update);
        std::this_thread::sleep_for(1ms);
    }
    throw std::runtime_error("stroke worker timeout");
}
// Recompose only the pixels handed to the presenter. A correct stored file
// alone would miss both a late first frame and dirty rectangles that trim a
// fractional edge, a shifted layer or the neighbour of a 256-pixel seam.
void quick_pixels() {
    const Rect page{0,0,538,281};
    for(bool aa:{true,false})for(bool vector:{false,true}) {
        auto p=Project::create(page.width,page.height,144,1,vector);
        auto& doc=*p.active().document;
        auto& layer=doc.data.layers.at(doc.data.current_layer);
        layer.common.x=7;layer.common.y=-3;
        if(!vector)layer.common.flags[2]=doc.data.active_plane()->common.flags[2]=1;
        PreviewOptions display;
        display.drawing_vector_antialias=aa;
        auto image=[&](const DocumentData& d) {
            return PreviewScene(d,nullptr,nullptr,display).render_layers(page);
        };
        auto run=[&](StrokeOptions o,const ToolPath& path,bool shape=true) {
            o.live_antialias=aa;
            auto before=image(doc.data);
            auto shown=before;
            Document whole(doc.data);
            whole.region_selection=doc.region_selection;
            const auto report=edit(p,o,path,shape);
            const auto type=std::to_string(int(o.tool))+(aa?" AA":" pixel")+(vector?" vector":" raster");
            if(!report.changed || !report.patch || report.patch->tiles.empty())
                throw std::runtime_error("No committed tiles for "+type);
            for(auto& [_,tile]:report.patch->tiles) {
                auto r=tile->area;
                for(int y=0;y<r.height;++y)for(int x=0;x<r.width;++x)
                    shown.set_pixel(x+r.x,y+r.y,tile->pixels.at(std::size_t(y)*r.width+x));
            }
            const auto after=image(doc.data);
            if(shown.pixels()!=after.pixels())throw std::runtime_error("Delayed pixels outside patch for "+type);
            if(vector && shape) {
                o.input_path=std::make_shared<ToolPath>(path);
                require(apply_paths(whole,o),"native whole-layer construction failed");
                auto lines=[](const DocumentData& d) {
                    const auto& owner=d.layers.at(d.current_layer);
                    return brush::drawing_strokes(owner,owner.current_plane);
                };
                if(lines(whole.data)!=lines(doc.data) || image(whole.data).pixels()!=after.pixels())
                    throw std::runtime_error("Retained geometry differs from whole-layer operation for "+type);
            }
            doc.undo();
            require(image(doc.data).pixels()==before.pixels(),"undo changed a different area");
            doc.redo();
            require(image(doc.data).pixels()==after.pixels(),"redo changed a committed edge");
        };
        auto s=options("studio/figures/line");
        s.line.pen_width_px=4;
        s.line.in_on=1;s.line.in_length_px=37;
        s.line.out_on=1;s.line.out_length_px=29;
        s.tool=Tool::Line;
        run(s,{{18.5,23.25},{528,260.875}});
        s.tool=Tool::Curve;
        run(s,{{31.625,230.25},{232.2,-127.25},{526.5,256.1}});
        run(options("studio/figures/bezier"),{{234,26},{378,242},{190,233},{400,35}});
        if(vector) {
            StrokeOptions erase;
            erase.tool=Tool::Eraser;erase.eraser.width_px=27;erase.eraser.vector_eraser_type=0;
            run(erase,{{251,19},{263,265}},false);
        } else {
            auto box=ToolPath{{246,162},{271,162},{271,202},{246,202}};
            run(options("studio/fillRegion/lasso"),box);
            auto paint=options("studio/fillRegion/active");
            paint.color=0xffff0000ffff0000ull;
            run(paint,{{254,193}});
            paint.tool=Tool::Bucket;
            paint.color=0xffffffff00000000ull;
            paint.fill_over=true;
            run(paint,{{254,193}},false);
            paint.slide_fill=false;paint.color=0xffffeeee00005555ull;
            run(paint,{{254,193}},false);
        }
    }
}

void filtered_line_art() {
    // Compare the actual colour bytes, including partial coverage at
    // crossings, against an independent full visibility-filtered composite.
    for(bool textured:{false,true}) {
        auto p=Project::create(580,330,144,1,true);
        auto& doc=*p.active().document;
        auto& data=doc.data;
        const auto layer=std::size_t(data.current_layer);
        auto& l=data.layers.at(layer);
        l.common.x=13;l.common.y=-9;
        const auto primary=std::size_t(l.current_plane);
        const auto color=std::size_t(std::ranges::find(l.planes,0x21220001u,&Plane::family)-l.planes.begin());
        require(color<l.planes.size() && color!=primary,"missing colour plane");
        p.select_plane(layer,primary);
        auto line=options("studio/figures/line");
        require(edit(p,line,{{40.5,8.25},{531,280.5}}).changed,"main line");
        p.select_plane(layer,color);
        if(textured) {
            StrokeOptions pen;pen.tool=Tool::Ink;pen.ink_style=brush::builtins()[1].style;pen.ink_title="Pencil";
            require(edit(p,pen,{{41,250},{209,170},{405,80},{537,34}},false).changed,"colour brush line");
        } else require(edit(p,line,{{42.25,254},{532,27}}).changed,"colour outline");
        auto above=make_layer(data.base,{});
        above.planes.at(above.current_plane).raster->set_pixel(252,141,Pixel::rgba8(52,91,36));
        doc.insert_layer(data.layers.size(),std::move(above),"Paint");
        PreviewOptions full;full.drawing_vector_antialias=true;
        auto fast=full;fast.retain_edit_buffers=true;
        const PreviewScene base(data,nullptr,{},fast);
        for(auto visible:{1,2,3}) {
            auto filtered=data;
            filtered.layers.back().common.flags[1]=0;
            auto& chosen=filtered.layers[layer].planes;
            chosen[primary].common.flags[1]=bool(visible&1);
            chosen[color].common.flags[1]=bool(visible&2);
            const PreviewScene reference(filtered,nullptr,{},full);
            for(auto crop:{Rect{0,0,580,330},Rect{229,93,120,63},Rect{500,281,80,49}}) {
                auto result=StrokeProjection::reference(base,data,filtered,crop,{});
                require(result.pixels()==reference.render_layers(crop).pixels(),
                        "filtered plane changed native coverage");
            }
        }
    }
}

void gradients() {
    const auto red=Pixel::rgba8(255,0,0),blue=Pixel::rgba8(0,0,255),green=Pixel::rgba8(0,255,0);
    auto p=Project::create(108,65,144,1,false);
    auto& doc=*p.active().document;
    auto raster=[&]() -> Raster& {return *doc.data.active_plane()->raster;};
    auto o=options("studio/gradient/linear");
    auto& r=o.process.ramp;
    r.stops.insert(r.stops.begin()+1,RampStop{.25,RampInk::Fixed,{0,65535,0}});
    std::vector<ToolPoint> line{{30.5,32.5},{70.5,32.5}};
    auto stamp=[&]{require(edit(p,o,line).changed,"gradient produced no edit");};
    auto mid=[&](int x){return raster().pixel(x,32);};
    r.edge=RampEdge::Repeat;stamp();
    require(mid(0)==green && mid(40)==green && mid(80)==green && mid(70)==red,"gradient period or negative edge");
    doc.undo();
    r.edge=RampEdge::Reflect;stamp();
    require(mid(20)==green && mid(40)==green && mid(70)==blue && mid(100)==green,"reflect edge");
    doc.undo();
    r.edge=RampEdge::Clip;r.reverse=true;stamp();
    require(!mid(18).a && mid(30)==blue && mid(60)==green && mid(70)==red && !mid(72).a,"reverse clipped gradient");
    doc.undo();
    r.reverse=false;r.shape=RampShape::Circle;
    r.new_layer=true;
    auto layers=doc.data.layers.size();
    auto original=raster();
    stamp();
    require(doc.data.layers.size()==layers+1 && raster().pixel(30,22)==green && mid(30)==red &&
            !mid(75).a,"radial stops or create layer");
    doc.undo();
    require(doc.data.layers.size()==layers && raster().same_pixels(original) && !doc.can_undo(),"one undo for new layer");
    r.new_layer=false;r.shape=RampShape::Ellipse;r.center=false;line={{10.5,10.5},{90.5,50.5}};stamp();
    require(raster().pixel(50,30)==red && raster().pixel(50,35)==green &&
            raster().pixel(90,30)==blue && !raster().pixel(90,50).a,"ellipse drag frame");
    doc.undo();
    auto fade=options("studio/gradient/alpha");fade.process.erase=true;
    for(int x=0;x<108;++x)raster().set_pixel(x,32,green);
    require(edit(p,fade,{{2.5,32.5},{62.5,32.5}}).changed && !mid(2).a && mid(32).a>31800 &&
            mid(32).a<33600 && mid(65)==green,"eraser ignored gradient alpha");
    doc.undo();
    auto simple=options("studio/gradient/linear").process.ramp;
    auto sample=[&](double t){return Ramp(simple,red,blue).preview(t);};
    require(sample(.5).r==32768 && sample(.5).b==32768,"standard color interpolation");
    simple.mix=RampMix::Linear;require(std::abs(int(sample(.5).r)-48192)<4,"linear light sample");
    simple.mix=RampMix::OKLab;
    auto lab=sample(.5);
    require(lab.r>35000 && lab.r<36500 && lab.g>20800 && lab.g<22000 && lab.b>41000 && lab.b<42500,
            "OKLab midpoint");
    simple.mix=RampMix::Perceptual;
    require(sample(.5)!=lab && sample(.5).r!=32768 && sample(0)==red && sample(1)==blue,"perceptual mix");
    auto first=sample(.3);
    simple.luminance=0;
    require(sample(.3)!=first,"perceptual luminance ignored");
    simple.luminance=5;
    refused([&]{sample(.3);},"out of range luminance");
    simple.luminance=3;
    simple.mix=RampMix::Standard;
    simple.stops.front().rate={{0,0},{1,0}};
    require(sample(.98)==red && sample(1)==blue,"step gradient");
    simple.stops.front().rate.clear();simple.dither=true;
    Ramp grain(simple,red,blue);
    auto c=grain.sample(.47,0,257,194);
    require(c==grain.sample(.47,0,257,194) && c!=grain.sample(.47,0,256,194),"dither noise jumped between previews");
    simple.stops.back().at=-.2;
    refused([&]{sample(0);},"out of bounds gradient node");
}
void contour_gradients() {
    auto p=Project::create(114,54,144,1,false);
    auto& doc=*p.active().document;
    auto raster=[&]() -> Raster& {return *doc.data.active_plane()->raster;};
    const auto red=Pixel::rgba8(255,0,0),blue=Pixel::rgba8(0,0,255),black=Pixel::rgba8(0,0,0);
    for(int y=0;y<54;++y) {
        raster().set_pixel(7,y,red);raster().set_pixel(107,y,blue);
    }
    for(int x=7;x<=107;++x) {
        raster().set_pixel(x,6,black);raster().set_pixel(x,48,black);
    }
    auto o=options("studio/fillRegion/tone");o.process.all_layers=false;
    auto at=[&](int x,int y=23){return raster().pixel(x,y);};
    auto seed=[&]{require(edit(p,o,{{57,25}}).changed,"freeform gradient empty");};
    seed();
    require(at(7)==red && at(107)==blue && at(57).r==at(57).b && at(57).a==65535 &&
            at(32)==Pixel::rgba8(191,0,64) && at(82)==Pixel::rgba8(64,0,191) && !at(4).a &&
            at(57,48)==black,"boundary weights or black exclusion");
    doc.undo();
    raster().set_pixel(57,6,Pixel::rgba8(0,255,0));
    seed();
    require(at(57,7).r==at(57,7).b && !at(57,7).g,"a one-pixel boundary displaced a dominant color");
    doc.undo();raster().set_pixel(57,6,black);
    o.process.ramp.density={{0,0},{.45,.91},{1,1}};
    seed();require(at(57).r>at(57).b,"density profile lost");
    doc.undo();o.process.ramp.density.clear();
    o.process.ramp.black=BoundaryInk::Primary;o.color=0xffff0000ffff0000ull;
    seed();require(at(52,7).g>61000 && at(52,6)==black,"black mapped to drawing color");
    doc.undo();
    for(int y=7;y<48;++y)raster().set_pixel(107,y,{});
    for(int y=7;y<48;++y)for(int x=8;x<107;++x)raster().set_pixel(x,y,Pixel::rgba8(255,255,255));
    o.process.ramp.black=BoundaryInk::Ignore;o.process.ramp.clear=BoundaryInk::Primary;
    seed();require(at(57).r==at(57).g && !at(57).b && at(57).a && !at(107).a,"transparent color substitution");
    doc.undo();o.process.ramp.clear=BoundaryInk::Include;
    seed();
    require(at(57).r==65535 && !at(57).b && !at(57).g && at(57).a>32000 && at(57).a<33500,
            "including a transparent boundary on a solid fill did not fade the interior");
    doc.undo();o.process.opacity=50;
    seed();
    require(at(57).a>48200 && at(57).a<50000 && at(57).g>42800 && at(57).g<44500,
            "partial opacity did not preserve the original color during fade");
    doc.undo();
}
void separate_boundaries() {
    const auto red=Pixel::rgba8(255,0,0),blue=Pixel::rgba8(0,0,255),green=Pixel::rgba8(0,255,0);
    BinaryMask area(304,64);
    for(int y=5;y<41;++y)for(int x=12;x<269;++x)if(x!=68 && x!=244)area.set(x,y);
    auto paint=[&](int x,int y){
        if(y<5 || y>=41)return Pixel{};
        if(x==11 || x==68)return red;
        if(x==244)return blue;
        if(x==269)return green;
        return Pixel{};
    };
    ContourRamp ramp({12,5,257,36},area,304,64,{},red,paint,{});
    require(ramp.color(15,15)==red && !ramp.color(68,15) && ramp.color(240,15)->b>63000 &&
            ramp.color(249,15)->r==0 && ramp.color(268,15)->g>62000 && !ramp.color(270,31),
            "separate flood components borrowed each other's contours");
}
void region() {
    auto p=Project::create(356,74,144,1,false);
    auto& doc=*p.active().document;
    auto raster=[&]() -> Raster& {return *doc.data.active_plane()->raster;};
    auto ink=Pixel::rgba8(0,0,0),red=Pixel::rgba8(255,0,0);
    for (int y=0;y<74;++y)raster().set_pixel(289,y,ink);
    auto fill=options("studio/fillRegion/active");
    require(edit(p,fill,{{12,22}}).changed && raster().pixel(280,57)==red && raster().pixel(289,5)==ink &&
            !raster().pixel(290,54).a,"flood crossed closed line or stopped at storage boundary");
    require(!edit(p,fill,{{22,4}}).changed,"identical flood recorded a step");
    doc.undo();
    require(!raster().pixel(4,2).a && !doc.can_undo(),"undo flood");
    fill.process.contiguous=false;
    require(edit(p,fill,{{12,22}}).changed && raster().pixel(291,15)==red && raster().pixel(289,15)==ink,
            "global matching failed outside the connected area");
    doc.undo();fill.process.contiguous=true;
    fill.process.grow=2;fill.process.corners=2;
    require(edit(p,fill,{{12,22}}).changed && raster().pixel(289,15)==red && !raster().pixel(290,15).a,
            "flood should extend to the line and stop there");
    doc.undo();fill.process.grow=-1;
    require(edit(p,fill,{{12,22}}).changed && !raster().pixel(288,15).a && raster().pixel(287,15)==red,
            "shrink did not respect negative radius");
    doc.undo();fill.process.grow=0;
    raster().set_pixel(289,45,Pixel{});
    fill.process.gap=1;
    require(edit(p,fill,{{41,5}}).changed && !raster().pixel(321,26).a,"gap closure");
    doc.undo();
    fill.process.gap=0;
    require(edit(p,fill,{{41,5}}).changed && raster().pixel(321,26).a,"open passage");
    doc.undo();
    auto oval=options("studio/selectRegion/ellipse");
    require(edit(p,oval,{{15,8},{55,48}}).changed && doc.region_selection.contains_document(40,20) &&
            !doc.region_selection.contains_document(15,9),"ellipse mask");
    auto brush=options("studio/selectRegion/remove");brush.process.diameter=5;
    require(edit(p,brush,{{1,24},{67,24}}).changed && !doc.region_selection.contains_document(35,24) &&
            doc.region_selection.contains_document(35,18),"selection trace");
    doc.undo();
    require(doc.region_selection.contains_document(35,24),"undo selection");
    auto gradient=options("studio/gradient/linear");
    require(edit(p,gradient,{{20.5,16},{40.5,16}}).changed,"linear gradient");
    auto mid=raster().pixel(30,18);
    require(!raster().pixel(2,18).a && raster().pixel(20,24)==red && mid.r==mid.b && mid.r>0 &&
            !mid.g && mid.a==65535 && raster().pixel(41,20)==Pixel::rgba8(0,0,255),"gradient coordinate or mask");
    doc.undo();doc.undo();
    require(!doc.region_selection.active(),"undo mask removal");
    auto lasso=options("studio/fillRegion/lasso");lasso.process.blend=1;
    raster().set_pixel(30,27,Pixel::rgba8(0,255,0));
    require(edit(p,lasso,{{0,0},{70,9},{50,70},{0,64}}).changed && raster().pixel(30,27)==ink &&
            raster().pixel(15,20)==red && !raster().pixel(81,20).a,"multiply over straight and transparent pixels");
    doc.undo();
    auto select=options("studio/selectRegion/wand");
    doc.data.active_plane()->common.flags[0]=1;
    require(edit(p,select,{{30,27}}).changed && doc.region_selection.contains_document(30,27) &&
           !doc.region_selection.contains_document(31,27),"locked plane selection");
}
void oblique_openings() {
    const auto base=options("studio/fillRegion/checked").process;
    auto run=[&](int shift,int width,int limit,bool mirror,bool swap,bool diagonal,bool narrow=true) {
        ProcessSettings s=base;
        s.gap=limit;s.diagonal=diagonal;s.narrow=narrow;
        constexpr int n=201;
        auto contour=[&](int x,int y) {
            if(swap)std::swap(x,y);
            if(mirror)x=n-1-x;
            return (x==21 && y>=25 && y<=173) || (x==177 && y>=25+shift && y<=173) ||
                (y==173 && x>=21 && x<=177) || (y==25 && x>=21 && x<=92) ||
                (y==25+shift && x<=177 && x>92+width) ||
                (y==80 && x>=80 && x<=120) || (x==92 && y>=66 && y<=98);
        };
        return solve_closed_area({0,0,n,n},{-20,-20,n+40,n+40},s,
            [](int x,int y){return x>=5 && y>=5 && x<196 && y<196;},
            [&](int x,int y){return contour(x,y)?Pixel::rgba8(0,0,0):Pixel{};},{});
    };
    for(bool mirror:{false,true})for(bool swap:{false,true})for(bool diagonal:{false,true}) {
        auto hole=run(2,5,4,mirror,swap,diagonal);
        auto closed=run(2,5,5,mirror,swap,diagonal);
        require(!hole.at(110,120),"a slanted opening wider than the closure setting was sealed");
        require(closed.at(110,120)==255 && closed.at(75,60)==255,
                "missed a short offset gap with no horizontal, vertical or diagonal bridge");
        require(!closed.at(15,15) && !closed.at(191,192),"a closure extended to the lasso");
        require(!run(2,6,5,mirror,swap,diagonal).at(110,120),"six-pixel opening was closed at five");
        auto big=run(6,20,20,mirror,swap,diagonal);
        require(big.at(119,111)==255 && !big.at(15,15),"large closure lost its enclosed area or escaped");
        require(!run(6,21,20,mirror,swap,diagonal).at(110,120),"twenty-one-pixel channel was blocked");
    }
    auto s=base;s.gap=20;
    auto all=[](int,int){return true;};
    Rect box{0,0,300,137},paper{-10,-10,352,180};
    auto ink=Pixel::rgba8(0,0,0);
    auto mark=solve_closed_area(box,paper,s,all,[&](int x,int y) {
        if((x==69 || x==75) && y>=32 && y<=88)return ink;
        if((x==130&&y==40) || (x==133&&y==42))return ink;
        if(x>=205 && x<=215 && (y==74 || y==83))return ink;
        if(y>=74 && y<=83 && (x==205 || x==215))return ink;
        return Pixel{};
    },{});
    require(mark.at(69,51) && !mark.at(72,51) && !mark.at(132,41),
            "a short open slit or two dust pixels became a filled patch");
    require(mark.at(211,79)==255,"isolated closed detail below the residual area threshold was removed");
    for(int width:{1,16,17,18,255,256,257,271,272,273,529})for(int gap:{1,10,11,20,64}) {
        Rect area{0,0,width,width>500?289:77};
        auto pattern=[](int x,int y) {
            auto dx=(x%121)-48,dy=(y%73)-37;
            auto n=dx*dx+dy*dy;
            bool arc=(n>=600 && n<739 && (dx<-11 || dx>6 || dy>4));
            return arc || ((x+3*y)%101==0)?Pixel::rgba8(0,0,0):Pixel{};
        };
        auto lasso=[&](int x,int y){return y>=2 && y<area.height-3 && x>0 && x<area.width-1;};
        s.gap=gap;
        s.parallel=false;
        auto simple=solve_closed_area(area,area,s,lasso,pattern,{});
        s.parallel=true;
        require(simple.coverage==solve_closed_area(area,area,s,lasso,pattern,{}).coverage,
                "vectorized enclosure changed the fringe or channel selection");
    }
    std::stop_source cancellation;cancellation.request_stop();
    refused([&]{solve_closed_area(box,paper,s,all,[](int,int){return Pixel{};},cancellation.get_token());},
            "cancelled enclosure continued");
}
void profile_silhouette(int n) {
    using Clock=std::chrono::steady_clock;
    auto cfg=options("studio/fillRegion/checked").process;
    constexpr auto ink=Pixel{1024,4096,4096,65535};
    for(auto bounds:{Rect{0,0,512,360},Rect{0,0,1920,1080},Rect{0,0,3840,2160}}) {
        auto width=bounds.width,height=bounds.height;
        std::vector<Pixel> reference(std::size_t(width)*height);
        for(int y=0;y<height;++y)for(int x=0;x<width;++x) {
            int u=x%300,v=y%310;
            double dy=140+.12*(u-136);
            auto r=std::hypot(u-145,v-dy);
            if((r>108 && r<112 && !(v<142 && u>=143 && u<155)) ||
               (r>32 && r<34) || (std::abs(v-dy)<1 && u>50 && u<242))
                reference[std::size_t(y)*width+x]=ink;
        }
        std::vector<std::uint8_t> expected;
        for(int k=0;k<n;++k) {
            auto start=Clock::now();
            auto out=solve_closed_area(bounds,{-8,-8,width+16,height+16},cfg,
                [&](int x,int y){return x>=4 && y>=4 && x<width-4 && y<height-4;},
                [&](int x,int y){return reference[std::size_t(y)*width+x];},{});
            double ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
            require(out.at(90,100)==255 && out.at(10,20)==0 && out.at(145,140)==255,"incorrect enclosure result");
            if(k)require(expected==out.coverage,"enclosure coverage changed on replay");
            else expected=out.coverage;
            std::cout<<std::fixed<<std::setprecision(3)<<"pass="<<k<<" size="<<width<<"x"<<height
                     <<" gap="<<cfg.gap<<" mask_ms="<<ms<<" covered="
                     <<std::ranges::count(out.coverage,std::uint8_t(255))<<std::endl;
        }
    }
}
void closed_areas() {
    auto p=Project::create(330,160,144,1,false);
    auto& doc=*p.active().document;
    auto& d=doc.data;
    const auto current=d.current_layer;
    for(auto& item:d.layers)if(&item!=&d.layers.at(current))item.common.flags[1]=0;
    auto target=[&]() -> Raster& {return *d.active_plane()->raster;};
    auto make=[&] {
        auto layer=make_layer(d.base,{});
        layer.common.flags[2]=1;layer.appearance.reference=true;
        d.layers.push_back(std::move(layer));
        return d.layers.size()-1;
    };
    auto line=make();
    auto paper=make();
    auto plane=[&](auto i) -> Raster& {auto& l=d.layers[i];return *l.planes[l.current_plane].raster;};
    auto ink=Pixel::rgba8(10,20,30),white=Pixel::rgba8(255,255,255);
    auto red=Pixel::rgba8(255,0,0);
    auto ring=[&](int l,int t,int r,int b,int gap=0) {
        for(int x=l;x<=r;++x) {
            if(x<(l+r)/2 || x>=(l+r)/2+gap)plane(line).set_pixel(x,t,ink);
            plane(line).set_pixel(x,b,ink);
        }
        for(int y=t;y<=b;++y){
            plane(line).set_pixel(l,y,ink);
            plane(line).set_pixel(r,y,ink);
        }
    };
    for(int y=0;y<160;++y)for(int x=0;x<330;++x)plane(paper).set_pixel(x,y,white);
    d.layers[paper].common.flags[0]=1;
    ring(25,18,117,121);ring(45,38,97,101);
    ring(160,18,300,121,5);
    plane(line).set_pixel(142,30,Pixel::rgba8(18,12,96,51));
    plane(line).set_pixel(142,40,Pixel::rgba8(18,12,96,52));
    plane(line).set_pixel(120,70,white);
    std::vector<ToolPoint> box{{12,8},{316,8},{316,143},{12,143}};
    auto fill=options("studio/fillRegion/checked");
    auto original=plane(line);
    fill.process.gap=4;
    require(edit(p,fill,box).changed,"underpaint produced no pixels");
    require(target().pixel(25,36)==red && target().pixel(68,66)==red && target().pixel(30,20)==red &&
           target().pixel(120,70)==red && !target().pixel(145,114).a && !target().pixel(185,90).a,
           "open gap, white stroke, outer contour or nested transparent center");
    require(!target().pixel(142,30).a && target().pixel(142,40)==red && plane(line).same_pixels(original),
           "tolerance or reference layer changed");
    doc.undo();
    fill.process.gap=5;
    require(edit(p,fill,box).changed && target().pixel(260,42)==red && target().pixel(231,18)==red &&
        !target().pixel(240,12).a,"closing 5 px slit at block boundary");
    doc.undo();
    fill.process.narrow=false;
    require(edit(p,fill,box).changed && target().pixel(260,42)==red && !target().pixel(231,18).a,
            "ignoring narrow apertures should keep the slit clear");
    doc.undo();
    fill.process.narrow=true;
    fill.process.closed=ClosedTarget::Transparent;
    require(edit(p,fill,box).changed && target().pixel(64,80)==red && !target().pixel(25,92).a,
           "transparent-only target included line art");
    doc.undo();
    d.layers[line].common.flags[2]=0;
    refused([&]{edit(p,fill,box);},"empty checked scope silently used unrelated layers");
    fill.process.source=FillSource::References;
    require(edit(p,fill,box).changed && target().pixel(175,25)==red,"reference flag not consulted");
    doc.undo();
    d.layers[paper].common.flags[0]=0;
    fill.process.closed=ClosedTarget::Silhouette;fill.process.source=FillSource::All;
    require(edit(p,fill,box).changed && target().pixel(140,100)==red && !target().pixel(4,10).a,
           "opaque reference did not cover lasso or escaped lasso");
    doc.undo();
    d.layers[paper].appearance.draft=true;
    fill.process.omit_draft=true;
    require(edit(p,fill,box).changed && !target().pixel(140,100).a,"excluded draft still used");
    auto restore=target();
    auto erase=options("studio/fillRegion/eraseClosed");
    erase.process.omit_draft=true;
    require(edit(p,erase,box).changed && !target().pixel(54,84).a && !target().pixel(25,36).a,"silhouette eraser");
    doc.undo();require(target().same_pixels(restore),"erase underpaint undo");
    doc.undo();
    auto initial=options("studio/fillRegion/silhouette");
    require(edit(p,initial,box).changed && !target().pixel(25,75).a && target().pixel(26,75)==red,
        "negative area scale did not pull in one pixel");
    doc.undo();
    initial.process.grow=2;initial.process.corners=1;
    require(edit(p,initial,box).changed && target().pixel(23,75)==red && !target().pixel(22,75).a,
        "positive disk scale outside requested support");
    doc.undo();
    auto selected=options("studio/selectRegion/shrink");
    selected.process.omit_draft=true;selected.process.omit_self=true;
    require(edit(p,selected,box).changed && doc.region_selection.contains_document(63,77) &&
            !doc.region_selection.contains_document(189,77),"shrink to enclosed region");
}
void rulers() {
    SnapGuide ruler{Output::GuideLine,{{0,0},{20,20}}};
    auto q=ruler.project({25,35,.25},{});
    require(q.x==30 && q.y==30 && q.pressure==.25,"straight guide or pressure");
    ruler.kind=Output::Parallel;
    q=ruler.project({12,5},{10,0});
    require(q.x-q.y==10,"parallel ruler");
    ruler.kind=Output::Symmetry;
    auto r=ruler.copy({5,12},1);
    require(std::round(r.x)==12 && std::round(r.y)==5,"symmetry reflected along wrong guide");
    ruler.kind=Output::Concentric;
    r=ruler.project({20,10},{10,14});
    require(r.x==14 && r.y==10,"concentric ruler");
}
void displace() {
    auto p=Project::create(350,188,200,1,false);
    auto& doc=*p.active().document;
    const auto raster=[&]()->Raster&{return *doc.data.active_plane()->raster;};
    for(int y=0;y<188;++y)for(int x=0;x<350;++x)
        raster().set_pixel(x,y,Pixel::rgba8(x&255,y,(x*y)&255,(x+2*y)&255));
    auto initial=raster();
    std::vector<ToolPoint> path{{106,76},{161,73},{230,117},{283,96}};
    for (auto mode:{"push","expand","pinch","left","right","clockwise","counter"}) {
        auto o=options(std::string("studio/liquify/")+mode);
        o.process.diameter=173;o.process.gpu=false;
        Gesture stroke(p,o,{{106,76},1});
        for (auto v:path) {
            stroke.feed({{v.x,v.y},1});
            auto preview=stroke.preview();
            require(initial.same_pixels(raster()),"intermediate warp modified the working layer");
        }
        require(stroke.finish({{283,96},1}) && !initial.same_pixels(raster()),"empty displacement");
        auto first=raster();
        require(first.pixel(349,0)==initial.pixel(349,0),"liquify wrote outside the footprint");
        doc.undo();
        require(initial.same_pixels(raster()) && !doc.can_undo(),"warp was not one undo step");
        o.process.parallel=false;
        require(edit(p,o,path,false).changed && raster().same_pixels(first),"parallel results depend on preview cadence");
        doc.undo();
        o.process.strength=0;
        require(!edit(p,o,path,false).changed && raster().same_pixels(initial),"zero strength displacement");
    }
    auto dot=options("studio/dot/pixel");
    require(edit(p,dot,{{105,41},{270,41}},false).changed,"pixel tool");
    for(int x=105;x<=270;++x) require(raster().pixel(x,41)==Pixel::rgba8(255,0,0) &&
               raster().pixel(x,42)==initial.pixel(x,42),"stair-step gap or widened pixel pen");
    doc.undo();
    auto clone=options("studio/clone/fixed");
    clone.process.src_x=110.5;clone.process.src_y=72.5;clone.process.diameter=20;
    require(edit(p,clone,{{276.5,72.5},{286.5,72.5}},false).changed,"copy source");
    auto expected=over(initial.pixel(276,72),initial.pixel(110,72));
    require(raster().pixel(276,72)==Pixel::rgba8((expected.r+128)/257,(expected.g+128)/257,
        (expected.b+128)/257,(expected.a+128)/257),"clone ignored the registered source or applied opacity twice");
    doc.undo();
    auto o=options("studio/liquify/push");
    o.process.diameter=217;o.process.dragged_only=true;
    doc.region_selection=rectangle_selection({125,10,151,163});
    require(edit(p,o,path,false).changed && !raster().same_pixels(initial),"selection blocked all displacement");
    for (int y=0;y<188;++y) for (int x=0;x<350;++x)
        if(!doc.region_selection.contains_document(x,y))
            require(raster().pixel(x,y)==initial.pixel(x,y),"selection did not confine displacement");
    require(raster().pixel(135,96)==initial.pixel(135,96),"read source outside traced selection");
    doc.undo();
    std::stop_source stop;
    stop.request_stop();
    refused([&]{canvas::parallel_tiles(4,true,stop.get_token(),[](auto){throw std::logic_error("unexpected call");});},
            "canceled work accepted");
    refused([&]{canvas::parallel_tiles(5,true,{},[](auto i){if(i==2)throw std::runtime_error("worker error");});},
            "parallel worker error lost");
}
void controlled_geometry() {
    // Evaluate the polynomial independently of the incremental construction.
    const std::array poses{PenAxes{3,10,352,100},PenAxes{29,18,355,980},
                           PenAxes{15,8,5,1550},PenAxes{-1,6,8,300}};
    auto half=path_pose(poses,Form::Cubic,2,5);
    require(std::abs(half.tilt_x-16.75)<1.e-8 && std::abs(std::remainder(half.rotation,360.))<1.e-8 &&
            half.time_ns==200,"cubic tablet pose changed rotation direction or used the handle tap as the endpoint");
    require(path_pose(poses,Form::Polyline,1,4).tilt_x==29 &&
            path_pose(poses,Form::Line,1,3).time_ns==200,"pose lost on polyline or straight input");
    const ToolPath controls{{10,60,.15},{10,20,.80},{90,20,.35},{90,60,.55}};
    auto cfg=options("studio/figures/bezier").process;
    auto curve=construct_paths(controls,cfg).at(0);
    require(curve.size()>2,"cubic reduced to chord");
    for(std::size_t i=0;i<curve.size();++i) {
        double t=double(i)/(curve.size()-1),u=1-t;
        double x=10+80*t*t*(3-2*t),y=60-120*t*u;
        double pressure=.15*u*u*u+2.4*t*u*u+1.05*t*t*u+.55*t*t*t;
        require(std::abs(curve[i].x-x)<1.e-8 && std::abs(curve[i].y-y)<1.e-8 &&
                std::abs(curve[i].pressure-pressure)<1.e-8,"cubic shape or pressure interpolation");
    }
    for(auto mode:{Output::GuideCurve,Output::Select,Output::DrawInk}) {
        cfg.output=mode;
        auto result=construct_paths(controls,cfg).at(0);
        require(result.size()==curve.size() && result[2].y==curve[2].y,"input changed with output");
    }
    cfg.output=Output::Speed;cfg.copies=3;cfg.diameter=2;
    auto traces=construct_paths(controls,cfg);
    auto mid=curve.size()/2;
    require(traces.size()==3 && traces[1][mid].y==curve[mid].y &&
            std::abs(traces.front()[mid].y-traces.back()[mid].y)>7.9,"speed lines ignored curve");
    cfg.output=Output::Focus;cfg.copies=4;
    auto rays=construct_paths(controls,cfg);
    require(rays.size()==4 && rays[0].front().x>10 && rays[0].front().y<60 &&
            std::abs(rays[1].back().x-10)<1.e-8 && std::abs(rays[1].back().y-140)<1.e-8,
            "focus rays discarded entered controls or center");
    cfg.input=Form::Polyline;cfg.output=Output::Divide;
    auto edges=construct_paths(ToolPath{{10,10},{50,10},{50,65}},cfg);
    require(edges.size()==2 && edges[0].size()==3 && edges[0][1].x==48 &&
            edges[0][1].y==12 && edges[1][1].x==52 && edges[1][1].y==8,
            "divider lost bend");
    cfg.output=Output::Speed;cfg.copies=65535;
    auto preview=construct_paths(ToolPath(180),cfg,4096);
    require(!preview.empty() && preview.size()*180<=4096 && preview.front().size()==180,
            "guide budget changed the original stroke or failed to bound copies");
    refused([&]{construct_paths(ToolPath(180),cfg);},"oversized speed lines were accepted");
}
void editable_curves() {
    Temporary tmp;
    auto p=Project::create(500,320,200,1,true);
    auto& doc=*p.active().document;
    auto lines=[](const DocumentData& d) {
        auto& layer=d.layers.at(d.current_layer);
        return brush::drawing_strokes(layer,layer.current_plane);
    };
    auto parabola=options("studio/figures/curve");
    require(edit(p,parabola,{{20,200},{48,20},{235,200}}).changed,"quadratic not drawn");
    auto previous=lines(doc.data);
    require(previous.size()==1 && previous.front().spans.size()==1 &&
            previous.front().spans.front().control_x==48*16 &&
            previous.front().spans.front().control_y==20*16,"quadratic handle was flattened");
    auto bezier=options("studio/figures/bezier");
    require(edit(p,bezier,{{10,170},{20,0},{430,280},{440,122}}).changed,"cubic not drawn");
    auto live=lines(doc.data);
    require(live.size()==2 && live[0]==previous[0],"native insertion changed previous curve");
    auto& spans=live.back().spans;
    require(spans.size()>1 && spans.size()<16,"cubic should use a compact chain of quadratic spans");
    for(unsigned k=0;k<=4096;++k) {
        double t=double(k)/4096,u=1-t;
        auto x=10*u*u*u+60*u*u*t+1290*u*t*t+440*t*t*t;
        auto y=170*u*u*u+840*u*t*t+122*t*t*t;
        auto s=std::min(spans.size()-1,std::size_t(t*spans.size()));
        auto actual=brush::point_on_span(spans[s],t*spans.size()-s);
        require(std::hypot(actual.x/16-x,actual.y/16-y)<.1,"stored cubic error exceeded 0.1 pixel");
    }
    doc.undo();require(lines(doc.data)==previous,"undo cubic changed earlier path");
    doc.redo();require(lines(doc.data)==live,"redo cubic changed span boundaries");
    p.save(p.active_id(),tmp.path/"figure.dga");
    auto reopened=Project::open(tmp.path/"figure.dga");
    require(lines(reopened.active().document->data)==live,"stored vector controls failed DGA round trip");
    // Native insertion must not bypass the existing clipping path.
    doc.region_selection=rectangle_selection({0,0,70,250});
    require(edit(p,bezier,{{15,170},{24,45},{410,202},{440,122}}).changed,"selected cubic not drawn");
    auto cropped=lines(doc.data);
    require(cropped.size()>live.size(),"selected cubic missing");
    for(std::size_t i=live.size();i<cropped.size();++i)for(auto& s:cropped[i].spans)
        require(std::max(s.x0,s.x1)<=71*16,"curve ignored clipping");
}
void geometry() {
    for(bool vector:{false,true}) {
        auto p=Project::create(260,100,200,1,vector);
        auto& doc=*p.active().document;
        auto lines=[&]{auto& l=doc.data.layers.at(doc.data.current_layer);return brush::drawing_strokes(l,l.current_plane);};
        for(auto mode:{"box","ellipse","polygon","line","curve","poly","bezier"}) {
            auto s=options(std::string("studio/figures/")+mode);
            auto u=edit(p,s,{{8,11},{16,42},{45,28},{118,84}});
            if(!u.changed)throw std::runtime_error(std::string("figure not drawn: ")+mode);
            if(vector)require(!lines().empty(),"lost native vector path");
            doc.undo();
            require(!doc.can_undo(),"figure created multiple history steps");
        }
        auto effect=options("studio/effects/speed");effect.process.copies=6;
        require(edit(p,effect,{{9,42},{231,42}}).changed,"speed lines");
        if(vector)require(lines().size()==6,"missing speed line");
        doc.undo();require(!doc.can_undo(),"effect split undo");
        auto balloon=options("studio/comic/thought");
        require(edit(p,balloon,{{23,26},{134,51}}).changed,"thought balloon");
        doc.undo();
        if(!vector)continue;
        auto straight=options("studio/figures/line");
        require(edit(p,straight,{{14,17},{123,17}}).changed,"straight line setup");
        auto old=lines();
        auto redraw=options("studio/redraw/line");
        require(edit(p,redraw,{{15,17},{61,47},{120,17}}).changed && lines()!=old,"ordinary DGA reshape");
        auto changed=lines();
        doc.undo();require(lines()==old,"reshape undo");doc.redo();require(lines()==changed,"reshape redo");
        auto width=options("studio/redraw/width");
        require(edit(p,width,{{15,17},{61,47},{120,17}}).changed && lines()!=changed,"redraw native line width");
        doc.undo();require(lines()==changed,"width undo");
    }
}
void symmetry() {
    auto p=Project::create(214,138,200,1,false);
    auto& doc=*p.active().document;
    auto pen=options("studio/dot/block");
    pen.guide=std::make_shared<const SnapGuide>(SnapGuide{Output::Symmetry,{{97.5,12},{97.5,43}},2,true});
    Gesture stroke(p,pen,{{21.5,55.5},1});
    auto preview=stroke.append({{27.5,61.5},1});
    auto pixel=[&](int x){return doc.data.active_plane()->raster->pixel(x,55);};
    require(preview && !preview->tiles.empty() && !pixel(21).a && !pixel(173).a,"symmetry touched source during preview");
    require(stroke.finish({{31,62},1}) && pixel(21).a&&pixel(173).a,"mirror copy missing");
    doc.undo();
    require(!pixel(21).a && !pixel(173).a && !doc.can_undo(),"mirror undo");
    auto v=Project::create(214,138,200,1,true);
    StrokeOptions vector;
    vector.guide=pen.guide;vector.pen.width_px=2;
    require(edit(v,vector,{{45,10},{55,23},{70,56}},false).changed,"reflected vector missing");
    auto& d=*v.active().document;
    auto paths=[&]{auto& l=d.data.layers[d.data.current_layer];return brush::drawing_strokes(l,l.current_plane);};
    require(paths().size()==2,"reflected vector identity");
    d.undo();require(paths().empty(),"both vectors should be removed");
}
void warp_stack() {
    Temporary dir;
    auto p=Project::create(620,158,144,1,true);
    auto& doc=*p.active().document;
    const auto vec=doc.data.current_layer;
    auto strokes=[&]{
        const auto& l=doc.data.layers.at(vec);
        return brush::drawing_strokes(l,l.current_plane);
    };
    auto o=options("studio/liquify/push");
    o.process.diameter=68;o.process.strength=84;o.process.gpu=false;
    const std::vector<ToolPoint> path{{254,54},{254,68},{252,78},{253,85}};
    auto line=options("studio/figures/line");
    require(edit(p,line,{{3,68},{610,68}}).changed,"create line through stamp");
    require(edit(p,line,{{40,9},{510,9}}).changed,"create distant line");
    auto base=strokes();
    require(base.size()==2,"line count before warp");
    auto n=doc.data.layers.size();
    for(unsigned i=0;i<4;++i) {
        auto paper=make_document(620,158,32,144);
        auto layer=paper.layers[paper.current_layer];
        layer.common.flags[2]=i==0;
        if(i==2)layer.common.flags[0]=1;
        if(i==3)layer.common.flags[1]=0;
        layer.common.x=int(i)*5;
        auto& raster=*layer.planes[layer.current_plane].raster;
        for(int x=200;x<300;++x)raster.set_pixel(x,68,Pixel::rgba8(175,119,72));
        doc.data.layers.push_back(std::move(layer));
    }
    auto touched=[&](std::size_t i){
        const auto& l=doc.data.layers.at(n+i);
        return !l.planes[l.current_plane].raster->pixel(253-l.common.x,68).a;
    };
    for(int scope:{0,1,2,3}){
        o.process.scope=scope;
        auto done=edit(p,o,path,false);
        auto warped=strokes();
        require(done.changed && warped.size()==2 && warped[0].line==base[0].line &&
            warped[0].spans.size()>base[0].spans.size() && warped[1]==base[1],"vector warp changed line identity or missed stamp");
        require(touched(0)==(scope>=2) && touched(1)==(scope==3) && !touched(2) && !touched(3),
                "warp scope, layer offset or visibility");
        doc.undo();
        require(strokes()==base && !touched(0) && !touched(1),"one undo must restore all planes");
        doc.redo();require(strokes()==warped && touched(0)==(scope>=2),"reapply stack");
        doc.undo();
    }
    const auto original_plane=doc.data.layers[vec].current_plane;
    duplicate_plane_entry(doc,vec,original_plane,original_plane+1);
    const auto duplicate=doc.data.layers[vec].current_plane;
    const auto clone=strokes();
    require(clone.size()==base.size() && clone.front().line!=base.front().line &&
            clone.front().spans.size()==base.front().spans.size(),"plane clone shared the editable vector graph");
    for(std::size_t i=0;i<base[0].spans.size();++i) {
        const auto& a=base[0].spans[i];
        const auto& b=clone[0].spans[i];
        require(a.model!=b.model && a.subcurve!=b.subcurve && a.vertex_a!=b.vertex_a && a.vertex_b!=b.vertex_b &&
            a.x0==b.x0 && a.y0==b.y0 && a.x1==b.x1 && a.y1==b.y1 &&
            a.control_x==b.control_x && a.control_y==b.control_y && a.width==b.width,"corrupt plane copy");
    }
    auto& list=doc.data.layers;
    ArtChecks checked;
    checked.planes.insert({list[vec].common.runtime_identity,list[vec].planes[duplicate].common.runtime_identity});
    checked.layers.insert(list[n].common.runtime_identity);
    doc.data.groups.push_back({611,0,n,"A"});
    doc.data.groups.push_back({612,611,n,"B"});
    list[n].appearance.group=612;
    list[n+1].appearance.group=612;
    list[n+2].appearance.group=611;
    checked.groups.insert(611);
    auto warp=selected_art(doc.data,checked,ArtUse::Warp);
    require(warp.size()==3 && warp.at(vec)==std::vector<std::size_t>{std::size_t(duplicate)} &&
            warp.contains(n) && warp.contains(n+1),"mixed targets included a hidden, locked or sibling plane");
    const auto roi=rectangle_selection({210,45,84,62},{},{620,158});
    doc.set_region_selection(roi);
    const auto movement=Homography::translate(0,21);
    auto move=transform_checked_art(doc.data,roi,roi,movement,warp,false);
    publish_transform(doc,std::move(move),"mixed");
    require(touched(0) && touched(1) && !touched(2) && strokes()!=clone &&
            brush::drawing_strokes(doc.data.layers[vec],original_plane)==base &&
            doc.region_selection.contains_document(238,113),"mixed move target or selection");
    doc.undo();
    require(strokes()==clone && !touched(0) && !touched(1) && !doc.region_selection.contains_document(238,113),
            "mixed targets did not share an undo step");
    auto far=rectangle_selection({5,2,20,17},{},{620,158});
    doc.set_region_selection(far);
    o.process.scope=2;
    o.targets=std::make_shared<const ArtTargets>(warp);
    require(!edit(p,o,path,false).changed && !touched(0) && strokes()==clone,"liquify ignored selection boundary");
    o.process.whole_canvas=true;
    require(edit(p,o,path,false).changed && touched(0) && touched(1) && !touched(2) && strokes()!=clone &&
            brush::drawing_strokes(doc.data.layers[vec],original_plane)==base && doc.region_selection==far,
            "liquify whole canvas marked the sibling plane or changed the active mask");
    doc.undo();require(strokes()==clone && !touched(0) && !touched(1),"one-step liquify undo failed");
    o.targets.reset();o.process.whole_canvas=false;
    auto material=Project::create(620,158,144,1,true);
    auto& drawing=*material.active().document;
    StrokeOptions pen;pen.tool=Tool::Ink;pen.ink_style=brush::builtins()[1].style;pen.ink_title="ink";
    require(edit(material,pen,{{8,68,.4},{107,68,.6},{520,68,.9},{590,68,.7}},false).changed,"vector ink setup");
    auto ink=drawing.data.active_plane()->ink;
    require(ink && ink->vector && ink->strokes.size()==1,"native brush material");
    o.process.scope=0;
    require(edit(material,o,path,false).changed,"material warp");
    auto changed=drawing.data.active_plane()->ink;
    require(changed && changed->strokes.size()==1 && !changed->rendered.same_pixels(ink->rendered),
            "material warp lost stroke or used stale texture");
    auto& native=*changed->strokes[0]->path;
    require(native.geometry.spans.size()+1==native.keys.size() && native.keys.size()>ink->strokes[0]->path->keys.size(),
            "missing width or pressure on inserted vertex");
    material.save(material.active_id(),dir.path/"warp.dga");
    auto opened=Project::open(dir.path/"warp.dga");
    auto loaded=opened.active().document->data.active_plane()->ink;
    require(!opened.active().ink_mismatch && loaded && loaded->rendered.same_pixels(changed->rendered) &&
        loaded->strokes[0]->path->geometry==native.geometry,"round trip changed geometry or material");
    auto at=std::size_t(drawing.data.current_layer);
    auto plane=std::size_t(drawing.data.layers[at].current_plane);
    duplicate_plane_entry(drawing,at,plane,plane+1);
    auto& copied=drawing.data.layers[at].planes[plane+1];
    require(copied.ink && copied.ink->strokes[0]->path->geometry.line!=native.geometry.line,
            "material clone did not rebind its line id");
    material.save(material.active_id(),dir.path/"copy-plane.dga");
    auto restored=Project::open(dir.path/"copy-plane.dga");
    const auto& planes=restored.active().document->data.layers[at].planes;
    require(!restored.active().ink_mismatch && planes[plane].ink && planes[plane+1].ink &&
            planes[plane+1].ink->strokes[0]->path->geometry.line!=planes[plane].ink->strokes[0]->path->geometry.line,
            "DGA copy reopened with a shared drawing or lost brush binding");
}
void material_display() {
    for(bool wet:{false,true}) {
        auto p=Project::create(604,328,144,1,true);
        auto& doc=*p.active().document;
        StrokeOptions pen;pen.tool=Tool::Ink;pen.ink_title="Variable";
        auto style=std::make_shared<brush::Style>();
        style->size=17;style->hardness=.72;style->mix=wet;style->ink_density=.38;
        auto& dyn=style->control(brush::Channel::Size);
        dyn.flags=16;dyn.minimum=.1;dyn.pressure.points={{0,0},{.61,.73},{1,1}};
        pen.ink_style=style;
        for(int i=0;i<3;++i) {
            auto y=128.+17*i;
            require(edit(p,pen,{{25,y,.2},{115,y+15,.8},{287,y,.57},{568,y,.9}},false).changed,
                    "material source line");
        }
        for(auto mode:{"push","expand","clockwise"}) {
            auto o=options(std::string("studio/liquify/")+mode);
            o.process.diameter=142;o.process.strength=72;o.process.gpu=false;
            PreviewOptions display;display.retain_edit_buffers=true;display.drawing_vector_antialias=true;
            auto stage=std::make_shared<StrokeSurface>();
            stage->base=std::make_shared<PreviewScene>(doc.data,nullptr,nullptr,display);
            auto image=[&](const PreviewScene& v){return v.render_layers({0,0,604,328}).pixels();};
            auto old=image(*stage->base);
            Gesture drag(p,o,{{256,134},.6},{},stage);
            for(int i=0;i<=9;++i) {
                drag.feed({{256.+i*2,134.+i*4},.7});
                if(i%3==0)(void)drag.preview();
            }
            require(stage->result!=nullptr,"material display missing");
            auto last=image(*stage->result);
            require(last!=old,"material preview stayed unchanged");
            std::optional<Patch> changed;
            require(drag.finish({{274,170},.7},&changed),"deformed material was not committed");
            const auto& data=doc.data;
            auto final=image(PreviewScene(data,nullptr,nullptr,display));
            require(final==last && image(*stage->result)==last,"material changed on release");
            const auto& ink=*data.active_plane()->ink;
            require(brush::replay(ink.base,ink.strokes).same_pixels(ink.rendered),"dry/wet replay changed deformed coverage");
            doc.undo();
            require(image(PreviewScene(doc.data,nullptr,nullptr,display))==old,"texture edit did not undo");
        }
    }
}
void all_layers() {
    auto p=Project::create(156,115,144,1,true);
    auto& doc=*p.active().document;
    const auto vec=doc.data.current_layer;
    auto rect=options("studio/figures/line");
    require(edit(p,rect,{{8,55},{134,55}}).changed,"multi-eraser vector");
    auto count=[&]{const auto& l=doc.data.layers[vec];return brush::drawing_strokes(l,l.current_plane).size();};
    require(count()==1,"through eraser setup");
    const int start=int(doc.data.layers.size());
    for(unsigned i=0;i<4;++i){
        auto paper=make_document(156,115,32,144);
        auto layer=paper.layers[paper.current_layer];
        layer.common.flags[2]=0;
        if(i==2)layer.common.flags[0]=1;
        if(i==3)layer.planes[layer.current_plane].common.flags[1]=0;
        layer.common.x=int(i)*2;
        auto& raster=*layer.planes[layer.current_plane].raster;
        for(int y=18;y<90;++y)for(int x=10;x<145;++x)raster.set_pixel(x,y,Pixel::rgba8(150,12,91));
        doc.data.layers.push_back(std::move(layer));
    }
    auto pixel=[&](int i,int x){
        const auto& layer=doc.data.layers.at(start+i);
        return layer.planes[layer.current_plane].raster->pixel(x-layer.common.x,55);
    };
    auto erase=options("studio/eraser/all");erase.eraser.width_px=11;
    require(edit(p,erase,{{91,31},{91,71}},false).changed,"through erase");
    require(!pixel(0,91).a && !pixel(1,91).a && pixel(2,91).a && pixel(3,91).a && pixel(0,50).a,
            "through eraser missed shifted pixels or changed hidden/locked layers");
    require(count()==2 && doc.data.current_layer==vec,"vector cut or active layer");
    doc.undo();require(count()==1 && pixel(1,91).a && pixel(0,91).a,"all layers did not undo together");
    doc.redo();require(count()==2 && !pixel(1,91).a && !pixel(0,91).a,"all layer redo");
}
void erase_scope() {
    auto p=Project::create(156,115,144,1,true);
    auto& doc=*p.active().document;
    const auto vec=doc.data.current_layer;
    auto line=options("studio/figures/line");
    const auto active=doc.data.layers[vec].current_plane;
    const auto& planes=doc.data.layers[vec].planes;
    auto trace=std::ranges::find(planes,0x21220001u,&Plane::family);
    require(trace!=planes.end(),"missing trace plane");
    auto red=std::size_t(trace-planes.begin());
    require(edit(p,line,{{8,44},{134,44}}).changed,"through main");
    p.select_plane(vec,red);
    require(edit(p,line,{{8,56},{134,56}}).changed,"through trace");
    p.select_plane(vec,active);
    auto& d=doc.data;
    auto add=[&](unsigned group) {
        auto sheet=make_document(156,115,32,144);
        auto& l=d.layers.emplace_back(sheet.layers.at(sheet.current_layer));
        l.common.flags[2]=0;
        l.appearance.group=group;
        auto& image=*l.planes[l.current_plane].raster;
        for(int y=12;y<80;++y)for(int x=20;x<144;++x)image.set_pixel(x,y,Pixel::rgba8(0,50,100));
    };
    d.groups={{1,0,0,"outer"},{2,1,0,"current"},{3,2,1,"inner"},{4,1,3,"sibling"}};
    d.layers[vec].appearance.group=2;
    add(3);add(2);add(4);add(1);add(0);add(0);
    d.layers.back().appearance.lock_alpha=true;
    auto count=[&](auto index){return brush::drawing_strokes(d.layers[vec],index).size();};
    auto ink=[&](int i) {
        const auto& l=d.layers.at(1+vec+i);
        return l.planes[l.current_plane].raster->pixel(90,50).a!=0;
    };
    const auto target=d.layers[vec].common.runtime_identity;
    for(bool material:{false,true})for(auto scope:{EraseScope::Layer,EraseScope::Group,EraseScope::All}) {
        auto tool=options("studio/eraser/all");tool.eraser.width_px=12;tool.process.erase_scope=scope;
        if(material) {
            auto tip=std::make_shared<brush::Style>();
            tip->size=14;tip->blend=brush::Composite::Erase;tip->erase_all=true;tip->erase_scope=scope;
            tool=StrokeOptions{};tool.tool=Tool::Ink;tool.ink_style=tip;tool.ink_title="Test";
        }
        require(edit(p,tool,{{90,22},{90,50},{90,76}},false).changed,"scoped eraser did nothing");
        require(count(red)==2 && count(active)==2 && d.current_layer==vec &&
                d.layers[vec].common.runtime_identity==target,"through owner omitted a line plane");
        require(ink(0)==(scope==EraseScope::Layer) && ink(1)==ink(0) &&
                ink(2)==(scope!=EraseScope::All) && ink(3)==ink(2) && ink(4)==ink(2) && ink(5),
                "eraser crossed a folder boundary or alpha lock");
        doc.undo();
        require(count(red)==1 && count(active)==1 && ink(0) && ink(1) && ink(2) && ink(4),
                "scoped eraser was not one undo");
    }
    d.layers[vec].appearance.group=0;
    auto tool=options("studio/eraser/all");tool.process.erase_scope=EraseScope::Group;
    require(edit(p,tool,{{90,22},{90,76}},false).changed && ink(0) && ink(4),
            "group mode at root expanded to every layer");
}
void material_eraser_range() {
    auto p=Project::create(524,174,144,1,true);
    auto line=options("studio/figures/line");
    line.process.diameter=1;
    require(edit(p,line,{{20,80},{495,80}}).changed,"eraser width fixture");
    auto& doc=*p.active().document;
    auto strokes=[&] {
        auto& l=doc.data.layers.at(doc.data.current_layer);
        return brush::drawing_strokes(l,l.current_plane);
    };
    auto initial=strokes();
    auto reaches=[&](int x){
        for(auto& path:strokes())for(auto& s:path.spans)
            if(std::abs(s.x0-16*x)<=1 || std::abs(s.x1-16*x)<=1)return true;
        return false;
    };
    for(bool all:{false,true}) {
        auto brush=std::make_shared<retas::brush::Style>();
        brush->size=20.75;
        brush->blend=retas::brush::Composite::Erase;
        brush->vector_erase=true;brush->erase_mode=0;brush->erase_all=all;
        auto& size=brush->control(retas::brush::Channel::Size);
        size.flags=16;size.minimum=.8;size.pressure.points={{0,0},{.5,.1},{1,1}};
        StrokeOptions style;style.tool=Tool::Ink;style.ink_style=brush;style.tablet=true;
        auto calibrated=std::make_shared<retas::brush::PressureCurve>(retas::brush::Graph{{{0,0},{.5,.2},{1,1}}});
        style.pressure_response=calibrated;
        auto near=[&](double y,double pressure) {
            return edit(p,style,{{231,y,pressure},{244,y,pressure},{281,y,pressure}},false).changed;
        };
        // A 20.75 px material at its 80% minimum reaches 8.3 px from the
        // path. A plain scalar pressure or rounded base cannot reproduce this.
        require(near(88.,.08) && strokes().size()==2,"minimum pressure missed a cross-tile line");
        doc.undo();require(strokes()==initial,"low-pressure eraser undo");
        require(!near(89.3,.05),"a small pressure erased beyond its actual diameter");
        require(near(90.75,1.),"fractional radius was rounded down before erasing");
        doc.undo();
        require(!near(90.95,1.),"fractional radius was rounded up before erasing");
        size.minimum=0;size.pressure.points={{0,0},{.5,0},{1,1}};
        require(!near(84.2,.5),"nonlinear eraser pressure became linear");
        size.flags=32;size.tilt_min=.1;size.tilt_max=1;
        size.tilt.points={{0,0},{1,1}};
        auto tilted=[&](double angle) {
            PenAxes axis{angle,0,0,1000000};
            Gesture g(p,style,{{245,86},1},axis);
            g.feed({{250,86},1},axis);
            return g.finish({{265,86},1},nullptr,axis);
        };
        require(!tilted(80) && tilted(0),"tilt-sensitive eraser radius did not follow pen elevation");
        doc.undo();
        size.flags=0;
        for(int mode:{0,1,2}) {
            brush->erase_mode=mode;
            brush->erase_intersections_all=false;
            doc.region_selection=rectangle_selection({246,52,21,65});
            require(near(80,1) && reaches(246) && reaches(267) && strokes().size()==2,
                    "selected eraser failed to clip to region edges");
            doc.undo();
            doc.region_selection=rectangle_selection({22,17,130,61});
            require(!near(80,1) && strokes()==initial,"eraser left the selection");
            doc.region_selection={};
        }
    }
}
void eraser_layers() {
    auto p=Project::create(311,147,144,1,true);
    auto guide=Project::create(311,147,144,1,true);
    auto line=options("studio/figures/line");line.process.diameter=1;
    require(edit(p,line,{{12,70},{289,70}}).changed,"crossing eraser horizontal");
    for(double at:{80.,190.})require(edit(guide,line,{{at,20},{at,125}}).changed,"crossing guides");
    auto& doc=*p.active().document;
    auto& d=doc.data;
    auto& g=guide.active().document->data;
    auto copy=g.layers.at(g.current_layer);
    copy.common.x=13;copy.common.flags[0]=1;
    d.layers.push_back(copy);
    auto paths=[&](const Layer& l){return brush::drawing_strokes(l,l.current_plane);};
    const auto bars=paths(d.layers.back());
    auto active=[&]{return paths(d.layers.at(d.current_layer));};
    const auto original=active();
    for(auto scope:{EraseScope::Layer,EraseScope::Group,EraseScope::All}) {
        auto through=options("studio/eraser/all");
        through.process.erase_scope=scope;through.process.intersect_layers=true;
        through.eraser.width_px=9;
        for(int method:{0,2}) {
            through.eraser.vector_eraser_type=method;
            require(edit(p,through,{{150,59},{150,83}},false).changed && active().size()==2,
                    "through eraser did not split line");
            auto pieces=active();
            auto ends_at=[&](int x){
                for(auto& piece:pieces)for(auto& span:piece.spans)
                    if(std::abs(span.x0-16*x)<=1 || std::abs(span.x1-16*x)<=1)return true;
                return false;
            };
            require(ends_at(93)==(method==2) && ends_at(203)==(method==2) && paths(d.layers.back())==bars,
                    "through reach and intersection reference were conflated");
            doc.undo();require(active()==original,"through intersection undo lost geometry");
        }
    }
    auto style=std::make_shared<brush::Style>();
    style->blend=brush::Composite::Erase;style->size=9;style->vector_erase=true;style->erase_mode=1;
    StrokeOptions pen;pen.tool=Tool::Ink;pen.ink_style=style;pen.ink_title="Brush eraser";
    auto erase=[&]{
        return edit(p,pen,{{150,59},{150,83}},false).changed;
    };
    auto setup=[&](int mode,bool all,bool stack) {
        style=std::make_shared<brush::Style>(*style);style->erase_mode=mode;
        style->erase_intersections_all=all;style->erase_all=stack;pen.ink_style=style;
    };
    for(bool stack:{false,true}) {
        setup(1,true,stack);
        require(erase() && active().size()==2,"visible locked crossings should cut two sides");
        std::vector<int> ends;
        for(auto& path:active())for(auto& q:path.spans) {ends.push_back(q.x0);ends.push_back(q.x1);}
        auto endpoint=[&](int x){return std::ranges::any_of(ends,[&](auto u){return std::abs(u-16*x)<=1;});};
        require(endpoint(93) && endpoint(203),"crossing offsets not respected");
        require(paths(d.layers.back())==bars && d.layers.back().common.flags[0],"read-only crossing was erased");
        doc.undo();require(active()==original,"undo changed crossing identities");
    }
    for(bool stack:{false,true}) {
        setup(1,true,stack);
        auto reaches=[&](int x){
            for(auto& path:active())for(auto& span:path.spans)
                if(std::abs(span.x0-16*x)<=1 || std::abs(span.x1-16*x)<=1)return true;
            return false;
        };
        doc.region_selection=rectangle_selection({112,31,172,77},{3,0});
        require(erase() && active().size()==2 && reaches(115) && reaches(203),
                "selection or the other layer's crossing was ignored");
        require(paths(d.layers.back())==bars,"cross-layer selection broke a locked reference");
        doc.undo();
        require(active()==original && doc.region_selection.contains_document(162,70),"selection undo");
        doc.region_selection=invert_selection(rectangle_selection({122,0,7,147}),311,147);
        require(erase() && active().size()==2 && reaches(129) && reaches(203) && !reaches(93),
                "cut jumped across a protected gap in the selection");
        doc.undo();
        doc.region_selection=rectangle_selection({9,27,111,82});
        require(!erase() && active()==original,"missed selection still cut a line");
        doc.region_selection={};
    }
    auto bars_mask=std::make_shared<Raster>(311,147,8,144);
    auto cells=std::make_shared<Bytes>(bars_mask->tile_bytes());
    for(int y=60;y<80;++y)for(int x=70;x<92;++x)(*cells)[y*Raster::tile_side+x]=255;
    bars_mask->tiles[{0,0}]=cells;
    d.layers.back().appearance.mask=bars_mask;
    setup(1,true,false);
    require(erase() && active().size()==1 && std::ranges::all_of(active()[0].spans,[](const auto& s) {
        return std::max(s.x0,s.x1)<=93*16+1;
    }),"masked peer left an invisible intersection");
    doc.undo();d.layers.back().appearance.mask.reset();
    d.layers.back().common.flags[1]=0;
    setup(1,true,false);require(erase() && active().empty(),"hidden intersection still served as a cut limit");
    doc.undo();d.layers.back().common.flags[1]=1;
    setup(1,false,false);require(erase() && active().empty(),"current owner scope read other vectors");
    doc.undo();
    setup(2,true,false);require(erase() && active().empty(),"whole eraser imported as intersection mode");
    doc.undo();setup(0,true,false);require(erase() && active().size()==2,"touch eraser");
    doc.undo();
    const auto& layer=d.layers.at(d.current_layer);
    drawing_edit::Index index(layer);
    drawing_edit::Magnet tip;
    require(tip.project(layer,index,{17,71},8,1)==VectorPoint{12,70},"magnet chose nearer span instead of endpoint");
    require(tip.project(layer,index,{91,76},8,1)==VectorPoint{91,70},"captured curve released too early");
    require(tip.project(layer,index,{98,79},8,1)==VectorPoint{98,79},"magnet would not release");
    require(tip.project(layer,index,{99,74},8,1)==VectorPoint{99,74},"reacquired outside narrow radius");
    require(tip.project(layer,index,{102,71},8,1)==VectorPoint{102,70},"failed narrow capture");
    setup(0,false,false);style->blend=brush::Composite::Normal;style->vector_magnet=true;style->magnet_power=.08;
    require(edit(p,pen,{{17,71},{58,75},{180,71}},false).changed,"magnetic material drawing");
    auto& trace=d.active_plane()->ink->strokes.front()->samples;
    require(trace.front().x==12 && trace.front().y==70 && trace.back().y==70,"worker discarded magnetic samples");
    doc.undo();
    auto back=make_layer(d.base,{});
    auto& bitmap=*back.planes[back.current_plane].raster;
    for(int y=50;y<100;++y)for(int x=110;x<195;++x)bitmap.set_pixel(x,y,Pixel::rgba8(30,41,57));
    d.layers.push_back(std::move(back));
    setup(0,false,true);style->blend=brush::Composite::Erase;style->vector_magnet=false;style->opacity=.5;
    require(erase() && active().size()==2,"brush stack eraser missing vector");
    auto& result=d.layers.back().planes[d.layers.back().current_plane];
    auto alpha=result.raster->pixel(150,70).a;
    require(alpha>0 && alpha<65535 && result.ink && result.ink->strokes.size()==1,
            "brush stack eraser lost opacity or stroke history");
    doc.undo();
    require(active()==original && d.layers.back().planes[d.layers.back().current_plane].raster->pixel(150,70).a==65535,
            "one undo failed to restore raster and vectors together");
}
void brush_references() {
    // A guide crosses a tile boundary. The owner and reference have
    // different origins, and the next pen centre can cross the line.
    auto p=Project::create(370,120,144,1,false);
    auto& doc=*p.active().document;
    auto& d=doc.data;
    auto id=d.current_layer;
    d.layers[id].common.x=3;
    auto source=make_layer(d.base,{});
    source.appearance.reference=true;source.common.x=-5;
    source.common.flags[0]=1;
    auto& raster=*source.planes.at(source.current_plane).raster;
    for(int v=0;v<120;++v)
        for(int x=136;x<139;++x)raster.set_pixel(x,v,Pixel::rgba8(0,0,0,x==136?192:255));
    d.layers.push_back(std::move(source));
    auto style=std::make_shared<brush::Style>();
    style->size=52;style->limit_reference=true;style->aa=0;style->reference_tolerance=.1;
    StrokeOptions pen;pen.tool=Tool::Ink;pen.ink_style=style;pen.ink_title="Bound ink";
    pen.color=0xffff00000000ffffull;
    auto mark=[&](int x,int y) {
        return edit(p,pen,{{double(x),double(y)},{double(x),double(y+1)}},false);
    };
    auto at=[&](int x,int y) {return bool(d.active_plane()->raster->pixel(x-3,y).a);};
    require(mark(125,36).changed && at(130,36) && !at(131,36) && !at(135,36),"brush crossed reference tile");
    require(mark(141,82).changed && at(138,82) && !at(130,82),"reference seed did not follow tip");
    auto ink=d.active_plane()->ink;
    require(ink && ink->strokes.size()==2 && ink->strokes.front()->references &&
       !ink->strokes.front()->references->load && ink->strokes.front()->references->tiles.size()==1,
       "brush kept a document or stored empty tiles");
    auto bytes=brush::encode_ink(d);
    auto copy=d;copy.active_plane()->ink.reset();copy.layers.back().common.flags[1]=0;
    require(brush::attach_ink(copy,bytes) && copy.active_plane()->ink &&
            brush::replay(copy.active_plane()->ink->base,copy.active_plane()->ink->strokes).same_pixels(ink->rendered),
            "reference re-read a live layer after reload");
    Temporary tmp;auto dest=tmp.path/"brush-refs.cel";
    p.save(p.active_id(),dest);
    auto reopened=Project::open(dest);
    require(!reopened.active().ink_mismatch && reopened.active().document->data.active_plane()->ink &&
            reopened.active().document->data.active_plane()->ink->rendered.same_pixels(ink->rendered),
            "guide-constrained brush did not survive CEL save and open");
    doc.undo();doc.undo();
    require(!at(125,36) && !at(141,82),"reference brush undo");
    auto change=[&]{style=std::make_shared<brush::Style>(*style);pen.ink_style=style;};
    change();style->expand_reference=true;style->reference_growth=8;
    require(mark(125,36).changed && at(133,36) && !at(134,36),"grow to strongest line leaked onto far side");
    doc.undo();change();style->reference_method=0;style->reference_growth=-2;
    require(mark(125,36).changed && at(128,36) && !at(129,36),"shrink reference coverage");
    doc.undo();change();style->reference_method=1;style->reference_growth=2;
    require(mark(125,36).changed && at(132,36) && !at(133,36),"round expansion ignored");
    doc.undo();change();style->expand_reference=false;style->reference_tolerance=1;
    require(mark(125,36).changed && at(134,36),"full tolerance retained a colour barrier");
    doc.undo();change();style->reference_tolerance=.1;
    d.layers.back().common.flags[1]=0;
    require(mark(125,36).changed && at(134,36) && !d.active_plane()->ink->strokes[0]->references,
            "hidden reference layer constrained paint");
    doc.undo();d.layers.back().common.flags[1]=1;
    doc.region_selection=rectangle_selection({117,25,26,22});
    require(mark(125,36).changed && at(117,35) && !at(116,35) && !at(140,35),"line mask overrode user selection");
    auto vec=Project::create(240,140,144,1,true);
    auto& data=vec.active().document->data;
    auto line=options("studio/figures/line");line.process.diameter=12;
    require(edit(vec,line,{{128,2},{128,137}}).changed,"reference vector setup");
    data.layers.at(data.current_layer).appearance.reference=true;
    data.layers.push_back(make_layer(data.base,{}));
    data.current_layer=int(data.layers.size()-1);
    change();style->reference_center=true;
    require(edit(vec,pen,{{118,55},{118,68}},false).changed,"centre-line brush contact");
    auto& out=*data.active_plane()->raster;
    require(out.pixel(126,60).a && !out.pixel(129,60).a,"vector centreline was sampled as full-width or not at all");
}
void wet() {
    auto p=Project::create(147,63,200,1,false);
    auto& doc=*p.active().document;
    for(int y=0;y<63;++y)
        for(int x=0;x<147;++x)doc.data.active_plane()->raster->set_pixel(x,y,
            x<72?Pixel::rgba8(255,0,0):Pixel::rgba8(0,0,255));
    auto initial=*doc.data.active_plane()->raster;
    for (auto kind:{"mix","blur","finger","wet"}) {
        auto s=options(std::string("studio/mix/")+kind);
        s.process.diameter=25;
        auto u=edit(p,s,{{31,35},{54,35},{75,35},{112,35}},false);
        if(!u.changed || initial.same_pixels(*doc.data.active_plane()->raster))
            throw std::runtime_error(std::string("unchanged wet tool ")+kind);
        require(doc.data.active_plane()->ink!=nullptr,"mix history unavailable");
        doc.undo();
        require(initial.same_pixels(*doc.data.active_plane()->raster),"wet undo");
    }
}
}
int main(int argc,char** argv)try {
    if(argc>=2 && std::string_view(argv[1])=="--enclose") {
        profile_silhouette(argc>=3?std::clamp(std::stoi(argv[2]),1,512):5);
        return 0;
    }
    std::set<std::string_view> ids;
    for (auto& d:recipes())require(ids.insert(d.id).second && recipe(d.id)==&d,"duplicate recipe");
    quick_pixels();filtered_line_art();rulers();region();gradients();contour_gradients();separate_boundaries();oblique_openings();closed_areas();wet();brush_references();eraser_layers();material_eraser_range();displace();controlled_geometry();editable_curves();geometry();warp_stack();material_display();all_layers();erase_scope();symmetry();
    std::cout<<"Tool settings, selection, fill, guides and feedback passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';return 1;
}
