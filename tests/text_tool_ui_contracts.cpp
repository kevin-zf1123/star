#include "main_window.hpp"
#include "io/document_io.hpp"
#include "io/text_render.hpp"
#include "platform_paths.hpp"
#include "retas/text_tool.hpp"
#include "retas/legacy_text.hpp"
#include "retas/raster_stroke_pixels.hpp"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextEdit>
#include <QTimer>
#include <iostream>
#include <exception>
#include <utility>
#include <stdexcept>
namespace {
int checks{};void check(bool yes,const char* message){++checks;if(!yes)throw std::runtime_error(message);}
void drain(){for(int i=0;i<3;++i)QApplication::processEvents();}
void mouse(paintman::Canvas* view,QEvent::Type type,QPointF doc,Qt::MouseButton button=Qt::LeftButton,Qt::KeyboardModifiers mods=Qt::NoModifier){
    const auto point=view->document_to_viewport().map(doc);QMouseEvent event(type,point,view->mapToGlobal(point.toPoint()),type==QEvent::MouseMove?Qt::NoButton:button,type==QEvent::MouseButtonRelease?Qt::NoButton:button,mods);QApplication::sendEvent(view,&event);
}
struct Fixture {
    std::shared_ptr<retas::Document> owner=std::make_shared<retas::Document>(retas::make_document(200,160));
    std::unique_ptr<paintman::Canvas> view=std::make_unique<paintman::Canvas>(owner);std::vector<QString> errors;
    Fixture(){view->resize(240,200);view->set_view_transform(1,{});view->tool="TEXT";view->text_operation=1;view->show();drain();view->error=[this](QString e){errors.push_back(e);};}
    void press(QPointF p={30,40}){mouse(view.get(),QEvent::MouseButtonPress,p);}
    void release(QPointF p={30,40}){mouse(view.get(),QEvent::MouseButtonRelease,p);}
};
std::exception_ptr timer_failure;
void dialog(const std::function<void(QDialog*)>& operation){QTimer::singleShot(0,[operation]{auto* d=qobject_cast<QDialog*>(QApplication::activeModalWidget());try{check(d&&d->objectName()=="text-editor-dialog","production text dialog opened");operation(d);}catch(...){timer_failure=std::current_exception();if(d)d->reject();}});}
void rethrow(){if(auto e=std::exchange(timer_failure,{}))std::rethrow_exception(e);}
void accept(QDialog* d,QString content="Hello"){auto* text=d->findChild<QTextEdit*>("text-editor-content");check(text,"text editor exists");text->setPlainText(content);d->accept();}
const retas::Plane& text_plane(const Fixture& f){for(const auto& l:f.owner->data.layers)for(const auto& p:l.planes)if(p.family==0x40000004)return p;throw std::runtime_error("text not found");}
std::size_t ink(const retas::Raster& r){std::size_t n{};for(int y=0;y<r.height;++y)for(int x=0;x<r.width;++x)n+=retas::raster_stroke_surface_pixel(r,x,y).a!=0;return n;}
void creation(){
    for(int op:{1,2}){Fixture f;f.view->text_operation=op;
        dialog([&](QDialog* d){check(f.owner->data.layers.size()==2&&!f.owner->modified()&&!f.owner->can_undo(),"real provisional graph without history");accept(d);});f.press();rethrow();
        check(f.owner->data.layers.size()==2&&f.owner->data.layers.back().family==(op==1?0x40000800u:0x48040800u),"operation creates typed owner");
        check(f.owner->modified()&&f.owner->can_undo()&&f.view->document_handoff_ready(),"creation owns one transaction");check(ink(*retas::text_raster_cache(text_plane(f)))>10,"real glyph pixels rendered");
        const auto parameters=retas::decode_text_parameters(text_plane(f).specific);check(parameters.text==retas::ascii("Hello")&&parameters.text_anchor==std::array<int,2>{0,0},"native text payload and local anchor");
        f.owner->undo();check(f.owner->data.layers.size()==1&&!f.owner->can_undo(),"one creation Undo");f.owner->redo();check(f.owner->data.layers.size()==2,"creation Redo");
        QTemporaryDir tmp;auto path=tmp.filePath("text.cel");f.owner->save(paintman::native_path(path));auto loaded=paintman::load_document_file(path);check(loaded.data.layers.back().planes[0].specific==text_plane(f).specific&&ink(*retas::text_raster_cache(loaded.data.layers.back().planes[0]))>10,"native save/reopen regenerates glyphs and retains parameters");
        retas::Document reopened(std::move(loaded.data));check(!reopened.modified()&&!reopened.can_undo()&&reopened.can_save_exact(),"reopen has clean empty history");check(f.errors.empty(),"creation reports no errors");
    }
    Fixture cancel;auto before=retas::encode_cel(cancel.owner->data);dialog([](QDialog* d){d->reject();});cancel.press();rethrow();check(retas::encode_cel(cancel.owner->data)==before&&!cancel.owner->modified()&&!cancel.owner->can_undo(),"cancel removes provisional graph and restores selection");
    Fixture zero;zero.view->text_attach_line=true;zero.press();zero.release();check(zero.owner->data.layers.size()==1&&!zero.owner->modified(),"zero length indicated gesture no-op");
    Fixture line;line.view->text_attach_line=true;line.press({20,20});mouse(line.view.get(),QEvent::MouseMove,{60,40},Qt::LeftButton,Qt::ShiftModifier);dialog([](QDialog* d){accept(d,"Line");});line.release({60,40});rethrow();
    const auto params=retas::decode_text_parameters(text_plane(line).specific);check(params.line_enabled&&params.line_anchor!=params.text_anchor&&line.owner->can_undo(),"line gesture records distinct enabled anchor");
}
void baking(){
    for(int depth:{1,2,8,16,24,32,64})for(int mode:{1,4}){QSettings().setValue("TextDlg/Data/TextColor",mode==4?0xffffff:0);Fixture f;auto& p=*f.owner->data.active_plane();p.raster=retas::Raster(200,160,depth,144);p.common.depth=depth;p.common.opacity_mode=mode;f.owner->data.layers[0].common.depth=depth;f.view->text_operation=0;
        dialog([](QDialog* d){accept(d,"B");});f.press();rethrow();check(f.owner->data.layers.size()==1&&(ink(*f.owner->data.active_plane()->raster)>0)==!(mode==4&&depth<=8),"all canonical depths bake without retaining text layer");
        f.owner->undo();check(ink(*f.owner->data.active_plane()->raster)==0&&!f.owner->can_undo(),"bake has one raster history item");f.owner->redo();check((ink(*f.owner->data.active_plane()->raster)>0)==!(mode==4&&depth<=8),"bake Redo restores pixels");check(f.errors.empty(),"bake errors empty");
    }
    Fixture refused;refused.view->text_operation=0;refused.owner->data.active_plane()->common.flags[1]=0;refused.press();check(refused.owner->data.layers.size()==1&&!refused.owner->can_undo(),"operation0 hidden target rejected before modal");
}
void editing(){
    Fixture f;dialog([](QDialog* d){accept(d,"Original");});f.press();rethrow();
    auto& layer=f.owner->data.layers.back();auto& plane=layer.planes[0];const auto before=plane.specific;const auto layout=paintman::text_layout(plane);const QPointF origin(layer.common.x,layer.common.y);const auto hit=origin+layout.bounds.center();
    f.press(hit);dialog([](QDialog* d){accept(d,"Changed");});f.release(hit);rethrow();check(retas::decode_text_parameters(text_plane(f).specific).text==retas::ascii("Changed"),"click existing text opens typed edit dialog");
    f.owner->data.layers[0].common.opacity=37;f.owner->undo();check(text_plane(f).specific==before&&f.owner->data.layers[0].common.opacity==37&&!retas::text_raster_cache(text_plane(f)),"typed text Undo preserves unrelated properties");f.owner->redo();check(retas::decode_text_parameters(text_plane(f).specific).text==retas::ascii("Changed"),"typed text Redo");
    const auto current=text_plane(f).specific;f.press(hit);dialog([](QDialog* d){d->findChild<QTextEdit*>("text-editor-content")->setPlainText("discard");d->reject();});f.release(hit);rethrow();check(text_plane(f).specific==current,"cancel restores full text snapshot");
    f.press(hit);mouse(f.view.get(),QEvent::MouseMove,hit+QPointF(8,6));f.release(hit+QPointF(8,6));check(retas::decode_text_parameters(text_plane(f).specific).text_anchor==std::array<int,2>{8,6},"text body drag moves text anchor");f.owner->undo();check(text_plane(f).specific==current,"anchor drag shares typed history");
    f.press(hit);mouse(f.view.get(),QEvent::MouseMove,hit+QPointF(3,4));f.view->cancel_gesture();check(text_plane(f).specific==current,"anchor cancellation restores geometry");
    // Accepting after an unrelated committed edit must retain the newer edit.
    f.press(hit);dialog([&](QDialog* d){bool rejected=false;try{f.owner->transact("other",[](auto& data){data.layers[0].common.opacity=41;});}catch(const std::logic_error&){rejected=true;}check(rejected,"modal graph lease rejects competing history");d->reject();});f.release(hit);rethrow();check(text_plane(f).specific==current&&f.owner->data.layers[0].common.opacity==37,"modal cancellation preserves existing content and history");
}
void codecs_and_limits(){
    retas::TextParameters p;p.text={0x82,0xa0,0x0d,0x82,0xa2};p.font_name=retas::ascii("MS UI Gothic");p.font_size=10;p.text_color=0x11223344;p.line_color=0xaabbccdd;p.line_enabled=-7;p.text_anchor={100,-200};p.line_anchor={300,-400};p.suffix={0x74,1,2,3};
    auto bytes=retas::encode_text_parameters(p);check(bytes.size()==57&&retas::decode_text_parameters(bytes)==p,"independent native wire fixture retains raw strings/colors/signed flag/anchor order/suffix");
    check(bytes[37]==0&&bytes[40]==100&&bytes[41]==255&&bytes[44]==56,"anchor bytes have native text-first order");
    bool rejected=false;try{retas::decode_text_parameters(std::span(bytes).first(20));}catch(const retas::FormatError&){rejected=true;}check(rejected,"truncated text rejected");
    p.text.resize(65536);rejected=false;try{retas::encode_text_parameters(p);}catch(const std::length_error&){rejected=true;}check(rejected,"oversized legacy text rejected");
    Fixture f;dialog([&](QDialog* d){f.view.reset();});f.press();rethrow();check(f.owner->data.layers.size()==1&&!f.owner->modified(),"destroying Canvas during dialog removes its provisional state");
}
void alpha_and_cache(){
    {retas::Raster target(4,1,32,144),glyph(4,1,32,144);target.set_pixel(0,0,retas::Pixel::rgba8(20,40,60));const auto before=target.pixel(0,0);glyph.tiles[{0,0}]=std::make_shared<retas::Bytes>(1,255);bool rejected=false;try{retas::bake_text_raster(target,glyph);}catch(const std::invalid_argument&){rejected=true;}check(rejected&&target.pixel(0,0)==before,"malformed glyph backing rejects before target mutation");}
    for(int depth:{32,64}){
        retas::Raster target(4,1,depth,144),glyph(4,1,32,144);glyph.set_pixel(0,0,retas::Pixel::rgba8(255,255,255));glyph.set_pixel(2,0,retas::Pixel::rgba8(255,255,255));
        const auto virgin=target.pixel(0,0);target.set_pixel(2,0,{111*257,222*257,33*257,7*257});const auto stored=target.pixel(2,0);
        retas::bake_text_raster(target,glyph,true);check(target.pixel(0,0)==retas::Pixel{virgin.r,virgin.g,virgin.b,65535}&&target.pixel(2,0)==retas::Pixel{stored.r,stored.g,stored.b,65535},"AlphaOnly preserves every destination RGB including virgin first glyph");
        retas::Raster empty(4,1,depth,144);retas::bake_text_raster(empty,glyph,true);check(empty.pixel(0,0).r==65535&&empty.pixel(2,0).r==65535,"AlphaOnly first allocation and subsequent pixel use the same white storage background");
    }
    for(int depth:{1,2,8}){retas::Raster target(4,1,depth,144),glyph(4,1,32,144);glyph.set_pixel(1,0,retas::Pixel::rgba8(30,40,50));retas::bake_text_raster(target,glyph,false);check(retas::raster_stroke_surface_pixel(target,1,0).a==65535,"low depth ordinary glyph sets bit/mask");retas::bake_text_raster(target,glyph,true);check(retas::raster_stroke_surface_pixel(target,1,0).a==0,"low depth subtype4 clears glyph coverage");}
    Fixture f;dialog([](QDialog* d){accept(d,"Cache");});f.press();rethrow();auto& p=f.owner->data.layers.back().planes[0];check(!p.raster&&retas::text_raster_cache(p),"text cache is separate from native raster target");auto params=retas::decode_text_parameters(p.specific);params.text=retas::ascii("Other");p.specific=retas::encode_text_parameters(params);check(!retas::text_raster_cache(p),"payload mutation invalidates old glyph cache");f.view->refresh();check(retas::text_raster_cache(p),"Canvas rebuilds cache from current payload");
}
void zero_geometry_and_budget(){
    QTemporaryDir tmp;auto data=retas::make_document(100,80);retas::Layer layer;layer.family=0x40000800;layer.common.width=layer.common.height=0;retas::Plane plane;plane.family=0x40000004;plane.common.width=plane.common.height=0;retas::TextParameters params;params.text=retas::ascii("Zero");plane.specific=retas::encode_text_parameters(params);layer.planes.push_back(plane);data.layers.push_back(layer);
    const auto path=tmp.filePath("zero.cel");retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(data));auto loaded=paintman::load_document_file(path);auto& p=loaded.data.layers.back().planes[0];check(p.common.width==0&&p.common.height==0&&retas::text_raster_cache(p)&&ink(*retas::text_raster_cache(p))>0,"native unused zero carrier sizes render against document geometry without changing wire metadata");
    auto invalid=retas::make_document(10,10);
    layer.planes={plane,plane};
    layer.planes.back().common.width=INT32_MAX;
    invalid.layers={layer};
    bool rejected=false;
    try{paintman::prepare_text_rasters(invalid);}catch(const std::length_error&){rejected=true;}
    check(rejected&&!invalid.layers[0].planes[0].runtime_text_cache,"invalid raw extent rejects before the first font allocation");
}
void padded_cache_budget(){
    auto data=retas::make_document(20,20);
    retas::Layer l;l.family=0x40000800;
    retas::Plane p;p.family=0x40000004;p.common.width=120000;p.common.height=1;
    p.specific=retas::encode_text_parameters({});l.planes={p,p};data.layers={l};
    check(paintman::text_cache_pixel_count(data)==2ull*469*256*256,"thin planes count padded tiles");
    paintman::prepare_text_rasters(data);
    for(const auto& item:data.layers[0].planes)
        check(retas::text_raster_cache(item)&&retas::text_raster_cache(item)->width==120000,"thin text planes keep their full width");
}
void creation_budget_dpi(){
    for(int dpi:{72,288}){
        Fixture f;for(int i=0;i<2;++i){retas::Layer l;l.family=0x40000800;retas::Plane p;p.family=0x40000004;p.common.width=p.common.height=dpi==72?2048:4096;p.common.resolution=dpi;p.specific=retas::encode_text_parameters({});const int effective=p.common.width*144/dpi;p.runtime_text_cache=std::make_shared<const retas::TextRasterCache>(retas::TextRasterCache{p.specific,p.common.width,p.common.height,double(dpi),retas::Raster(effective,effective,32,144)});l.planes={p};f.owner->data.layers.push_back(l);}
        const std::uint64_t side=dpi==72?4096:2048;
        check(paintman::text_cache_pixel_count(f.owner->data)==2*side*side,"text caches use document DPI");
        dialog([](QDialog* d){accept(d,"Fit");});f.press();rethrow();
        check(f.owner->data.layers.size()==4&&f.owner->can_undo()&&f.errors.empty(),"create text alongside resident mixed-DPI caches");
    }
}
void mixed_dpi(){
    auto data=retas::make_document(100,80);retas::Layer l;l.family=0x40000800;l.common.width=100;l.common.height=80;retas::Plane p;p.family=0x40000004;p.common.width=200;p.common.height=160;p.common.resolution=288;retas::TextParameters parameters;parameters.text=retas::ascii("Mixed");parameters.text_anchor={20,20};p.specific=retas::encode_text_parameters(parameters);l.planes={p};data.layers.push_back(l);paintman::prepare_text_rasters(data);
    const auto* glyph=retas::text_raster_cache(data.layers.back().planes[0]);check(glyph&&glyph->resolution==144&&glyph->width==100&&glyph->height==80,"mixed-DPI text derives a cache in document pixels");
    auto preview=retas::PreviewScene(data).render_layers({0,0,100,80});const auto composite=data.composite();std::size_t visible{};
    for(int y=0;y<80;++y)for(int x=0;x<100;++x){const auto a=preview.pixel(x,y);const auto b=composite.pixel(x,y),c=data.composite_pixel(x,y);check(a.a==b.a/257&&b==c,"Canvas/core/export text geometry agrees at mixed DPI");visible+=b.a!=0;}check(visible>0,"mixed-DPI comparison contains rendered glyphs");data.base.dpi=72;check(data.has_unrendered_content(),"core identifies glyph caches requiring a new document-DPI render");paintman::prepare_text_rasters(data);check(!data.has_unrendered_content()&&retas::text_raster_cache(data.layers.back().planes[0])->resolution==72,"UI regenerates glyphs after document DPI changes");
}
void ownership_and_pixels(){
    QSettings().setValue("TextDlg/Data/TextColor",0);Fixture f;dialog([&](QDialog* d){bool blocked=false;try{f.owner->transact("competing",[](auto& data){data.layers[0].common.opacity=21;});}catch(const std::logic_error&){blocked=true;}check(blocked,"provisional graph excludes competing snapshots");d->reject();});f.press();rethrow();check(!f.owner->has_text_preview()&&!f.owner->can_undo()&&f.owner->data.layers.size()==1,"reject releases ownership without ghost history");
    dialog([](QDialog* d){accept(d,"Move");});f.press();rethrow();const auto& layer=f.owner->data.layers.back();const auto hit=QPointF(layer.common.x,layer.common.y)+paintman::text_layout(layer.planes[0]).bounds.center();
    paintman::Canvas sibling(f.owner);sibling.resize(240,200);sibling.tool="TEXT";sibling.set_view_transform(1,{});sibling.show();drain();
    const auto before=f.view->grab().toImage(),other_before=sibling.grab().toImage();f.press(hit);mouse(f.view.get(),QEvent::MouseMove,hit+QPointF(12,8));f.view->cancel_gesture();check(f.view->grab().toImage()==before&&sibling.grab().toImage()==other_before,"anchor cancellation refreshes pixels in every shared Canvas");
    f.owner->undo();check(f.owner->data.layers.size()==1,"cancel leaves only original create transaction");f.owner->redo();check(f.owner->data.layers.size()==2,"Redo has no cancelled preview");
    // Release may be the first delivered changed position. Its refresh callback
    // can destroy the invoking Canvas before finish_text resumes.
    f.press(hit);f.view->changed=[&]{f.view.reset();};f.release(hit+QPointF(4,3));check(!f.view&&!f.owner->has_text_preview(),"release refresh may destroy Canvas without retaining preview ownership");
    Fixture cancellation;dialog([&](QDialog* d){QObject::connect(d,&QDialog::rejected,d,[&]{cancellation.view.reset();});cancellation.view->cancel_gesture();});cancellation.press();rethrow();check(!cancellation.view&&!cancellation.owner->has_text_preview()&&cancellation.owner->data.layers.size()==1,"queued modal cancellation may destroy Canvas after graph rollback");
}
void production(){QTemporaryDir tmp;const auto path=tmp.filePath("initial.cel");retas::write_file_atomic(paintman::native_path(path),retas::encode_cel(retas::make_document(200,160)));paintman::MainWindow window;window.open_file(path);auto* canvas=window.active_canvas();check(canvas,"production Canvas");QAction* tool{};for(auto* a:window.findChildren<QAction*>())if(a->data().toString()=="TEXT")tool=a;check(tool,"TEXT production action");tool->trigger();check(canvas->tool=="TEXT","TEXT selectable");auto* op=window.findChild<QComboBox*>("text-operation");auto* line=window.findChild<QCheckBox*>("text-attach-line");check(op&&line,"production text provider");op->setCurrentIndex(2);line->setChecked(true);check(canvas->text_operation==2&&canvas->text_attach_line,"provider publishes operation and DirectionText");}
}
int main(int argc,char** argv){QApplication app(argc,argv);QStandardPaths::setTestModeEnabled(true);QTemporaryDir settings;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());QCoreApplication::setOrganizationName("retas-t01");QCoreApplication::setApplicationName("text");try{creation();baking();editing();codecs_and_limits();alpha_and_cache();zero_geometry_and_budget();padded_cache_budget();creation_budget_dpi();mixed_dpi();ownership_and_pixels();production();std::cout<<checks<<" text checks passed\n";return 0;}catch(const std::exception& e){std::cerr<<"FAIL "<<checks<<": "<<e.what()<<'\n';return 1;}}
