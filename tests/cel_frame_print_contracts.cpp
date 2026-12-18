#include "vector_document_geometry_fixture.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/frame_move.hpp"
#include "retas/layer_plane.hpp"
#include "../src/canvas/cel_print_image_internal.hpp"
#include <QCoreApplication>
#include <QSettings>
#include <QTemporaryDir>
#include <cstdlib>
#include <iostream>
#include <new>
#ifdef RETAS_TEST_CEL_PRINT_ADAPTER
#include "../src/ui/io/print_workflow.hpp"
#endif
using namespace retas;
using namespace retas_test;
namespace {
int checks{};long fail_after=-1;std::stop_source* cancel_on_tile{};
void check(bool v,const char* why){++checks;if(!v)throw std::runtime_error(why);}
template<class F>void rejects(F f,const char* why){bool bad{};try{f();}catch(const std::exception&){bad=true;}check(bad,why);}
DocumentData frame(bool origin=true){auto d=make_document(600,500,32,100);d.base.lengths[2]={300,0,100};d.base.lengths[3]={250,0,100};d.base.lengths[4]={400,0,100};d.base.lengths[5]={300,0,100};for(int i=0;i<4;++i)d.base.lengths[10+i]={double((i+1)*10),0,100};Layer l;l.family=0x40001000;Plane p;p.family=origin?0x40001008:0x40002008;p.specific=encode_frame_parameters({origin?FramePoint{999,-999}:FramePoint{300,250},100,0},Bytes{0xfa,0x11});l.planes.push_back(p);d.layers.push_back(l);return d;}
Raster print(const DocumentData& d){auto image=render_cel_text_print_image(d);check(bool(image),"bounded Frame print graph admitted");return std::move(*image);}
void draw(cel_print_detail::PreparedImage& p){auto& image=p.pixels;cel_print_detail::draw_frames(p.frames,image.width,image.height,image.width,image.height,p.budget,[&](int x,int y){return image.pixel(x,y);},[&](int x,int y,Pixel c){image.set_pixel(x,y,c);});}
Layer inverse(const BaseInfo& base){LayerCreateOptions o;o.family=0x40000200;auto l=make_layer(base,o);AdjustParameters p;p.kind=FilterKind::Level;LevelSettings s;s.channels[0].output_low=255;s.channels[0].output_high=0;p.settings=s;l.planes[0].specific=encode_adjust_parameters(p);return l;}
void literals(){
    {const auto d=frame();const auto g=frame_print_geometry(d,{1,0});check(g.safe_area[0]==FramePoint{120,120}&&g.safe_area[9]==FramePoint{110,130}&&g.safe_area[10]==FramePoint{110,350}&&g.safe_area[19]==FramePoint{120,360}&&g.safe_area[20]==FramePoint{460,360}&&g.safe_area[29]==FramePoint{470,350}&&g.safe_area[30]==FramePoint{470,130}&&g.safe_area[39]==FramePoint{460,120},"independent safe-area corner literals retain document-DPI insets and quarter-centimeter radius");}
    auto d=frame();const auto wire=encode_cel(d);auto prepared=cel_print_detail::prepare(d,CelPrintTextFonts::None,{});check(bool(prepared)&&prepared->frames.size()==50,"Frame plan contains four outline, forty safe-area and six mark segments");draw(*prepared);check(prepared->pixels.pixel(100,100)==Pixel::rgba8(100,100,100),"outer Frame outline overwrites opaque ink");check(prepared->pixels.pixel(105,250)==Pixel::rgba8(217,217,217,65)&&prepared->pixels.pixel(300,250)==Pixel::rgba8(188,188,188,114),"independent native Frame behind-mixer literals retain alpha until paper finish");
    auto out=print(d);check(out.pixel(105,250)==Pixel::rgba8(217,217,217)&&out.pixel(300,250)==Pixel::rgba8(188,188,188)&&out.pixel(0,0)==Pixel::rgba8(255,255,255),"Frame paper finish keeps complement RGB and whites empty alpha");check(encode_cel(d)==wire,"Frame getter does not rewrite stale Origin cache or native suffix");
    d.layers[0].planes[0].raster->set_pixel(300,250,Pixel::rgba8(220,10,30));d.layers[0].planes[0].raster->set_pixel(100,100,Pixel::rgba8(1,2,3));out=print(d);check(out.pixel(300,250)==Pixel::rgba8(220,10,30)&&out.pixel(100,100)==Pixel::rgba8(100,100,100),"faint helpers stay behind opaque artwork while outline writes over it");
    d=frame();d.layers[0].planes[0].raster->set_pixel(105,250,Pixel::rgba8(255,0,0,128));check(print(d).pixel(105,250)==Pixel::rgba8(236,108,108),"Frame alpha64 consumes retained partial content alpha with shift8 rather than divide255");
    d=frame();d.layers.push_back(inverse(d.base));check(print(d).pixel(100,100)==Pixel::rgba8(100,100,100)&&print(d).pixel(105,250)==Pixel::rgba8(217,217,217),"Frame postpass ignores assigned Adjust tables");
    for(bool origin:{false,true})for(int mode:{1,2,4,5}){d=frame(origin);auto& l=d.layers[1];l.common.opacity=0;l.common.opacity_mode=mode;l.common.depth=64;l.common.resolution=288;l.common.position={Length{999,3,72},Length{-999,2,288}};l.runtime_vector_cache_present=false;auto& c=l.planes[0].common;c.opacity=0;c.opacity_mode=5;c.depth=1;c.resolution=72;c.color=0xffff0000ffff0000ull;c.x=999;c.y=-999;c.width=1;c.height=1;check(print(d).pixel(100,100)==(origin?Pixel::rgba8(100,100,100):Pixel::rgba8(42,38,145)),"Frame ignores owner/child raster metadata, density, modes, fixed color and vector cache state");}
    d=frame();d.layers[1].common.x=20;d.layers[1].common.y=-10;check(print(d).pixel(100,100)==Pixel::rgba8(100,100,100),"Origin world position reads document lengths independently of layer raw XY");d=frame(false);d.layers[1].common.x=200;d.layers[1].common.y=150;d.layers[1].planes[0].specific=encode_frame_parameters({{100,100},100,0});check(print(d).pixel(100,100)==Pixel::rgba8(42,38,145),"Camera point adds raw owner origin once");
    d=frame();d.layers[1].planes.push_back(frame(false).layers[1].planes[0]);d.layers[1].current_plane=0;check(print(d).pixel(100,100)==Pixel::rgba8(42,38,145),"forward Frame child traversal includes noncurrent Camera and later outline wins");std::swap(d.layers[1].planes[0],d.layers[1].planes[1]);check(print(d).pixel(100,100)==Pixel::rgba8(100,100,100),"saved Frame child order determines outline overwrite");
    d=frame();d.layers.push_back(frame(false).layers[1]);check(print(d).pixel(100,100)==Pixel::rgba8(42,38,145),"Frame owners draw forward in an independent final pass");
    for(bool owner:{false,true}){d=frame();if(owner)d.layers[1].common.flags[1]=0;else d.layers[1].planes[0].common.flags[1]=0;check(print(d).pixel(100,100)==Pixel::rgba8(255,255,255),"Frame retains both owner and child visibility gates");}
    for(bool dga:{false,true}){d=frame();d.dga=dga;check(print(decode_cel(encode_cel(d))).pixel(300,250)==Pixel::rgba8(188,188,188),"CEL/DGA reload retains authoritative Origin and Frame paper pixels");}
    d=frame(false);d.layers[1].planes[0].specific=encode_frame_parameters({{300,250},50,90});const auto g=frame_print_geometry(d,{1,0});check(g.outline[0]==FramePoint{375,150}&&print(d).pixel(375,150)==Pixel::rgba8(42,38,145),"rotated scaled Camera uses existing native matrix geometry");
    d=frame(false);d.layers[1].planes[0].specific=encode_frame_parameters({{0,0},100,0});check(print(d).pixel(200,0)==Pixel::rgba8(42,38,145),"negative Frame endpoints clip safely at page edge");d.layers[1].planes[0].specific=encode_frame_parameters({{300,250},0,0});check(print(d).pixel(300,250)==Pixel::rgba8(42,38,145),"zero-scale Frame keeps native degenerate one-pixel outline");
}
void colors_and_adapter(){
    auto d=frame();const cel_print_detail::FrameColors colors{0x000056ef34cd12abull,0x0000f0aa80bb20ccull};auto prepared=cel_print_detail::prepare(d,CelPrintTextFonts::None,colors);draw(*prepared);check(prepared->pixels.pixel(100,100)==Pixel::rgba8(18,52,86)&&prepared->pixels.pixel(105,250)==Pixel::rgba8(196,205,213,65),"Frame consumes each preference WORD high byte and ignores preference alpha");
#ifdef RETAS_TEST_CEL_PRINT_ADAPTER
    for(unsigned alpha:{1u,2u,3u,31u,127u,128u,191u,254u}){auto plain=make_document(2,1);plain.layers[0].planes[0].raster->set_pixel(0,0,Pixel::rgba8(17,34,51,alpha));plain.layers[0].planes[0].raster->set_pixel(1,0,Pixel::rgba8(255,0,0,alpha));const auto original=paintman::cel_print_image(plain,{}),scaled=paintman::cel_print_image(plain,{},QSize{7,3}),expected=original.scaled(QSize{7,3},Qt::IgnoreAspectRatio,Qt::FastTransformation);check(scaled==expected,"unframed partial-alpha output retains existing opaque-before-Qt-scaling pixels");}
    QSettings saved;saved.setValue("PrefInfo/StandardFrameColor",qulonglong{colors.standard});saved.setValue("PrefInfo/CameraFrameColor",qulonglong{colors.camera});const auto image=paintman::cel_print_image(d,{});cel_print_detail::finish(prepared->pixels,prepared->budget);for(int y=0;y<500;++y)for(int x=0;x<600;++x){const auto c=image.pixel(x,y);const auto p=prepared->pixels.pixel(x,y);check(qRed(c)==p.r/257&&qGreen(c)==p.g/257&&qBlue(c)==p.b/257&&qAlpha(c)==255,"actual QImage Frame consumer matches private CPU plan and explicit settings");}
    for(auto size:{QSize{1200,1000},QSize{300,250}}){const auto scaled=paintman::cel_print_image(d,{},size);const int x=size.width()/6,y=size.height()/5;check(scaled.pixel(x,y+1)==qRgb(18,52,86)&&scaled.pixel(x+1,y+1)==qRgb(255,255,255),"actual output-size adapter scales content first and stamps Frame at one output-pixel width");}
    check(paintman::cel_print_image(frame(false),{}).pixel(100,100)==qRgb(32,128,240),"actual QImage adapter passes independent Camera preference high bytes");
    auto mixed=decode_cel(vector_shape_render_fixture());mixed.layers[0].common.opacity=50;for(int i=2;i<6;++i)mixed.base.lengths[i]=d.base.lengths[i];mixed.layers.push_back(d.layers[1]);check(paintman::cel_print_image(mixed,{}).pixel(16,12)==qRgb(128,128,255),"actual Frame mixture retains Shape-specific owner density through native content preparation");
    check(paintman::cel_print_image(d,{1,1,{0x40001000}}).pixel(100,100)==qRgb(255,255,255),"nonempty NotPrint formal print consumer excludes Frame");saved.remove("PrefInfo");
#endif
}
void failures(){
    auto d=frame();const auto wire=encode_cel(d);std::stop_source stop;stop.request_stop();rejects([&]{render_cel_text_print_image(d,CelPrintTextFonts::None,stop.get_token());},"pre-cancelled Frame print rejects without output");std::stop_source late;cancel_on_tile=&late;rejects([&]{render_cel_text_print_image(d,CelPrintTextFonts::None,late.get_token());},"late Frame tile allocation cancellation rejects private result");cancel_on_tile=nullptr;check(late.stop_requested()&&encode_cel(d)==wire,"cancelled Frame print preserves complete native source");
    fail_after=0;bool failed{};try{(void)render_cel_text_print_image(d);}catch(const std::bad_alloc&){failed=true;}fail_after=-1;check(failed&&encode_cel(d)==wire,"Frame preparation allocation failure preserves source");
    d=frame();d.layers[1].planes[0].specific.resize(23);d.layers[1].common.flags[1]=0;rejects([&]{print(d);},"hidden Frame retains structural payload framing admission");d=frame();d.layers[1].planes[0].specific=encode_frame_parameters({{},1001,0});rejects([&]{print(d);},"active Frame scale outside finite geometry certificate rejects");d.layers[1].common.flags[1]=0;check(print(d).pixel(100,100)==Pixel::rgba8(255,255,255),"hidden Frame skips inactive geometry scalar validation");
    d=frame();d.layers[1].planes[0].family=0x40004008;check(!render_cel_text_print_image(d),"unknown Frame child keeps independent fallback domain");d=frame();d.layers[1].planes[0].opaque=true;check(!render_cel_text_print_image(d),"opaque Frame child keeps independent fallback domain");
    d=frame();d.base.lengths[4]={100000000,0,100};
    const auto span=cel_print_detail::prepare(d,CelPrintTextFonts::None,{});
    check(span&&!span->frames.empty(),"the frame plan can retain long clipped segments");
    d=frame();d.base.lengths[0]={20001,0,100};
    rejects([&]{print(d);},"an out-of-domain print page is rejected before target allocation");
    d=frame();auto p=cel_print_detail::prepare(d,CelPrintTextFonts::None,{});p->budget.work=UINT64_MAX-1;int writes{};rejects([&]{cel_print_detail::draw_frames(p->frames,600,500,600,500,p->budget,[](int,int){return Pixel{};},[&](int,int,Pixel){++writes;});},"Frame line work is admitted before any write");check(writes==0,"exhausted prior content budget prevents first Frame write");
    const auto l=d.layers[1];d.layers.assign(1000,l);
    const auto multi=cel_print_detail::prepare(d,CelPrintTextFonts::None,{});
    check(multi&&multi->frames.size()==1000*p->frames.size(),"each frame owner contributes all its segments");
}
}
void* operator new(std::size_t n){if(fail_after==0){fail_after=-1;throw std::bad_alloc();}if(fail_after>0)--fail_after;if(cancel_on_tile&&n==262144){auto* s=cancel_on_tile;cancel_on_tile=nullptr;s->request_stop();}if(auto* p=std::malloc(n?n:1))return p;throw std::bad_alloc();}
void* operator new[](std::size_t n){return ::operator new(n);}void operator delete(void* p)noexcept{std::free(p);}void operator delete[](void* p)noexcept{std::free(p);}void operator delete(void* p,std::size_t)noexcept{std::free(p);}
int main(int argc,char** argv){QCoreApplication app(argc,argv);QCoreApplication::setOrganizationName("retas-frame-print-tests");QCoreApplication::setApplicationName("core");QTemporaryDir dir;if(!dir.isValid())return 2;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());try{literals();colors_and_adapter();failures();std::cout<<checks<<" CEL Frame print checks passed\n";return 0;}catch(const std::exception& e){fail_after=-1;cancel_on_tile=nullptr;std::cerr<<"after "<<checks<<" checks: "<<e.what()<<'\n';return 1;}}
