#include "finish_export.hpp"
#include "support.hpp"
#include "../project/files.hpp"
#include "retas/cel_folder.hpp"
#include "retas/retas_resources.hpp"
#include "retas/tga.hpp"
#include "retas/tsf.hpp"
#include "retas/batch_image_codec.hpp"
#include "retas/studio/color.hpp"
#include "retas/vector_color_metadata.hpp"
#include <algorithm>
#include <array>
#include <iostream>

using namespace retas;
using namespace retas::studio;
namespace {
constexpr auto derived=ScoreBank::Derived;
Project sample(bool vector) {
    CutSpec spec;
    spec.name="Shot";
    spec.width=132;
    spec.height=80;
    spec.frames=24;
    spec.fps=24;
    spec.drawings=2;
    spec.hold=3;
    spec.tracks=6;
    spec.vector=vector;
    auto p=Project::create_cut(spec);
    if(vector) {
        const std::array<VectorBrushStrokeSample,3> pts{{{{10,20},1},{{31,38},1},{{111,54},1}}};
        require(p.stroke(p.key(p.active_id()),{},pack_ink(0),pts),"vector input");
    } else {
        auto& plane=*p.active().document->data.active_plane();
        plane.pixels_changed=true;
        plane.raster->set_pixel(1,1,Pixel::rgba8(36,105,165,128));
    }
    return p;
}
void check_names(const fs::path& path) {
    auto p=sample(true);
    const auto base=p.active_id();
    const std::array<std::string,6> names{"A","Bup","Empty","B","A_go_a","A_go"};
    for(std::size_t i=1;i<names.size();++i) {
        p.sheet()->rename_layer(i,ascii(names[i]));
        if(i==2)continue;
        const auto id=p.add_drawing(derived,i,i,"1",true);
        const std::array<VectorBrushStrokeSample,2> pts{{{{10.,double(i)*10},1},{{100.,double(i)*10},1}}};
        require(p.stroke(p.key(id),{},pack_ink(0),pts),"independent strokes");
    }
    set_exposure(*p.sheet(),derived,0,7,{Mark::Blank,{}},p.encoding());
    set_exposure(*p.sheet(),derived,0,9,{Mark::Drawing,"1"},p.encoding());
    const auto sheet=encode_score(p.sheet()->data());
    const auto version=p.key(base);
    finish::Options options;
    options.sheet_images=true;
    options.style[2].change_main=true;
    options.style[2].main_color=0x0442ab;
    auto plan=finish::Plan::capture(p,options);
    finish::Progress progress;
    auto result=std::move(plan).write(path,progress);
    require(result.core&&result.pictures==6&&result.pages&&progress.done==6,"incomplete cut export");
    require(!fs::exists(path/"Empty") && read_file(path/"Shot.sxf")==sheet && p.key(base)==version,
            "empty slot, score or current stroke changed");
    const auto tsf=decode_tsf(read_file(path/"Shot.tsf"));
    require(tsf.main.width==132&&tsf.main.height==80&&tsf.main.fps==24&&tsf.main.source_count==24&&
        tsf.pages.size()==7&&tsf.items.size()==7,"timing header");
    for(std::size_t i=0;i<names.size();++i){
        auto& page=tsf.pages.at(i+1);
        auto& item=tsf.items.at(page.words0[1]);
        require(item.name==ascii(names[i]) && page.name==item.name,"track shifted in material table");
        if(i==2){require(item.children.empty(),"empty track borrows a different asset");continue;}
        auto expected=names[i]+"0001.tga";
        require(item.path==ascii(names[i]) && item.children.front().name==ascii(expected) &&
                fs::is_regular_file(path/names[i]/expected),"source group/file mislinked");
        require(page.cells.at(i).exposure==1,"first exposed frame failed to link");
        if(i){
            auto cel=decode_tga(read_file(path/names[i]/expected));
            const auto has_line = [&](int y) {
                for (int x=0;x<cel.width;++x)
                    if(cel.pixel(x,y)==Pixel::rgba8(4,66,171))return true;
                return false;
            };
            require(has_line(int(i)*10) && !has_line(int(i)*10+10),"wrong track image or ink");
        }
    }
    auto& frames=tsf.pages[1].cells;
    require(frames[2].exposure==1&&frames[3].exposure==2&&!frames[8].exposure&&frames[12].exposure==1,
            "TGA holds and blank exposures");
    auto bytes=read_file(path/"A/A0001.tga");
    const auto image=decode_tga(bytes);
    require(bytes[2]==10&&bytes[16]==24&&image.width==132&&image.height==80,"TGA RLE defaults");
    require(decode_retas_resource_archive(bytes).has_value(),"mainline plate missing");
    bool ink=false;
    for(int y=0;y<image.height;++y)for(int x=0;x<image.width;++x){
        auto color=image.pixel(x,y);
        if(color==Pixel::rgba8(255,255,255))continue;
        require(color==Pixel::rgba8(4,66,171),"non-binary trace or main ink replacement");
        ink=true;
    }
    require(ink,"empty TGA");
    auto q=Project::open(path);
    require(q.resolve(derived,4,4).has_value() && q.resolve(derived,5,5).has_value() &&
        q.resolve(derived,4,4)!=q.resolve(derived,5,5),"reopened exported tracks alias");
    refused([&]{finish::Plan::capture(p,options).write(path,progress);},"overwrote delivery");
    require(read_file(path/"A/A0001.tga")==bytes,"changed existing image");
    finish::Progress cancel;
    cancel.stop.request_stop();
    refused([&]{finish::Plan::capture(p,options).write(path/"cancelled",cancel);},"ignored cancellation");
    require(!fs::exists(path/"cancelled"),"published incomplete output");
}
void check_alpha(const fs::path& root) {
    auto p=sample(false);
    finish::Options options;
    options.white=false;options.compressed=false;
    options.core_sheet=false;
    finish::Progress progress;
    auto plan=finish::Plan::capture(p,options);
    p.active().document->data.active_plane()->raster->set_pixel(1,1,Pixel::rgba8(255,255,255));
    auto path=root/"rgba";
    auto result=std::move(plan).write(path,progress);
    auto b=read_file(path/"A/A0001.tga");
    auto image=decode_tga(b);
    require(b[16]==32 && b[2]==2 && (b[17]&15)==8 && image.pixel(1,1)==Pixel::rgba8(36,105,165,128) &&
        image.pixel(0,0).a==0 && !result.core && !fs::exists(path/"Shot.tsf"), "straight TGA or independent snapshot");
    auto& base=p.active().document->data.base;
    base.lengths[6]={3,0,base.dpi};base.lengths[7]={4,0,base.dpi};
    auto trimmed=finish::prepare(p.active().document->data,{},false,p.encoding(),{});
    require(trimmed.base.width()==129&&trimmed.base.height()==76,"crop paper margins");
    auto full=finish::prepare(p.active().document->data,{},true,p.encoding(),{});
    require(full.base.width()==132&&full.base.height()==80,"preserve margins");
}
void check_fraction(const fs::path& root) {
    auto p=sample(true);
    auto extra=p.add_drawing(derived,0,9,"5",true);
    auto id=p.add_drawing(derived,0,13,"a0.5",true);
    auto before=encode_score(p.sheet()->data());
    finish::Progress progress;
    auto result=finish::Plan::capture(p,{}).write(root,progress);
    auto tsf=decode_tsf(read_file(root/"Shot.tsf"));
    auto& cells=tsf.pages.at(1).cells;
    require(result.nonstandard==1&&cells[13].exposure!=0&&cells[13].exposure!=cells[9].exposure&&
        cells[9].exposure==5&&cells[18].exposure==cells[13].exposure,"fraction collapsed into integer");
    require(read_file(root/"Shot.sxf")==before&&p.resolve(derived,0,9)==extra&&p.resolve(derived,0,13)==id,
            "changed electronic timing");
    auto q=Project::open(root);
    require(q.resolve(derived,0,9)!=q.resolve(derived,0,13)&&q.resolve(derived,0,13)&&
        q.drawing(*q.resolve(derived,0,13)).number=="a0.5","decimal registration missing on reopen");
}
void check_manual_mapping(const fs::path& path) {
    auto p=sample(true);
    auto id=p.active_id();
    p.sheet()->rename_layer(1,ascii("A_go"));
    for (int frame:{7,14})
        set_exposure(*p.sheet(),derived,1,frame,{Mark::Drawing,"9"},p.encoding());
    p.map_exposure(derived,1,7,id);
    const auto before=encode_score(p.sheet()->data());
    finish::Options options;
    options.exposed=true;
    finish::Progress progress;
    auto result=finish::Plan::capture(p,options).write(path,progress);
    auto tsf=decode_tsf(read_file(path/"Shot.tsf"));
    const auto& cells=tsf.pages.at(2).cells;
    require(!result.unmatched && cells.at(7).exposure==9 && cells.at(14).exposure==9 &&
                tsf.items.at(2).children.size()==1 &&
                read_file(path/"A_go/A_go0009.tga")==read_file(path/"A/A0001.tga"),
            "mapped exposure was blank, duplicated, or resolved to the wrong track");
    auto q=Project::open(path);
    auto assigned=q.resolve(derived,1,7);
    require(assigned && assigned==q.resolve(derived,1,14) && q.drawing(*assigned).number=="9" &&
                read_file(path/"Shot.sxf")==before && p.manual_mapping(derived,1,7)==id,
            "cross-track export altered source timing or registration");
}
void check_shadow(const fs::path& root) {
    auto p=sample(true);
    auto& data=p.active().document->data;
    create_shadow_layer(data,{});
    auto& layer=data.layers.front();
    auto& paint=*layer.planes.front().raster;
    const auto ink=Pixel::rgba8(75,122,165);
    paint.set_pixel(30,20,ink);
    layer.common.x=3;
    layer.common.y=2;
    layer.planes.front().pixels_changed=true;
    data.base.lengths[6]={3,0,data.base.dpi};
    data.base.lengths[7]={4,0,data.base.dpi};
    const auto margin=raster_export_page(data.base,{}).offset;
    finish::Progress progress;
    finish::Options opts;
    auto bytes=[&](const std::string& dir, bool on) {
        opts.style.at(std::size_t(finish::Group::Animation)).include.at(std::size_t(RasterExportCategory::Shadow))=on;
        auto path=root/dir;
        finish::Plan::capture(p,opts).write(path,progress);
        return read_file(path/"A/A0001.tga");
    };
    auto with=bytes("shadow",true), without=bytes("no-shadow",false);
    auto archive=decode_retas_resource_archive(with);
    auto empty=decode_retas_resource_archive(without);
    require(archive && empty && archive->find(retas_resource_document_data) &&
                !empty->find(retas_resource_document_data), "shadow export switch ignored");
    auto visible=decode_tga(with);
    auto fg=decode_retas_ff06_raster(archive->find(retas_resource_document_data)->payload,
                                    visible.width,visible.height,data.base.dpi);
    require(fg.raster.pixel(33-margin[0],22-margin[1])==ink &&
                visible.same_pixels(decode_tga(without)), "shadow paint offset incorrect or baked into TGA");
}
void formats(const fs::path& root){
    auto p=sample(true);
    finish::Progress progress;
    for(auto f:{finish::Format::Cel,finish::Format::Png,finish::Format::Bmp,finish::Format::Sgi,
                finish::Format::Pic,finish::Format::Tiff,finish::Format::Yuv,finish::Format::Pict,finish::Format::Jpeg}){
        auto codecs=default_batch_image_codecs();
        const auto ext=std::string(finish::suffix(f));
        auto codec=codecs.find(ext);
        if(!codec||!codec->encode)continue;
        finish::Options opts;
        opts.format=f;
        if(f==finish::Format::Cel)opts.style[2].vectors=finish::VectorMode::Vector;
        auto dest=root/ext;
        auto result=finish::Plan::capture(p,opts).write(dest,progress);
        auto b=read_file(dest/"A"/("A0001."+ext));
        require(!b.empty(),"empty image");
        if(f==finish::Format::Cel){
            auto doc=decode_cel(b);
            require(!doc.dga&&doc.layers.front().family==0x21200000&&
                !vector_line_plane_references(doc.layers.front().planes.at(1)).empty(),"CEL vector became raster");
        }else if(codec->decode){
            auto q=codec->decode(ext,b,{});
            require(q.data.base.width()==132&&q.data.base.height()==80,"wrong encoded geometry");
        }
    }
}
} // namespace
int main(int argc,char** argv) try {
    if(argc==3&&std::string_view(argv[1])=="--sample") {
        check_names(argv[2]);
        return 0;
    }
    if(argc>=3){
        auto p=Project::open(argv[1]);
        finish::Options opts;
        if(argc>3) opts.sheet_images=true;
        auto plan=finish::Plan::capture(p,opts);
        finish::Progress progress;
        std::cout<<plan.films.size()<<" drawings, "<<plan.unmatched<<" unresolved starts\n"<<std::flush;
        auto result=std::move(plan).write(argv[2],progress);
        std::cout<<result.pictures<<" TGA, "<<result.pages<<" page images, "<<result.nonstandard<<" aliases\n";
        return 0;
    }
    Temporary tmp;
    check_names(tmp.path/"ink");
    check_alpha(tmp.path);
    check_fraction(tmp.path/"fractions");
    check_manual_mapping(tmp.path/"mapped");
    check_shadow(tmp.path);
    formats(tmp.path);
    return 0;
} catch(const std::exception& e) {
    std::cerr<<e.what()<<"\n";
    return 1;
}
