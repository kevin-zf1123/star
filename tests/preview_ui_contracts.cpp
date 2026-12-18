#include "canvas/canvas.hpp"
#include "panels/light_table.hpp"
#include <QApplication>
#include <QMouseEvent>
#include <QPointer>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
void setup(paintman::Canvas& canvas){canvas.resize(80,64);canvas.set_view_transform(1,{});canvas.tool="SPUI";canvas.spuit_settings.get_from=2;canvas.use_alpha=true;}
void press(paintman::Canvas& canvas,QPointF point){
    const auto p=canvas.document_to_viewport().map(point);QMouseEvent event(QEvent::MouseButtonPress,p,p,p,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(&canvas,&event);
}
retas::Pixel sample(paintman::Canvas& canvas,QPointF point){
    std::optional<retas::Pixel> value;canvas.color_picked=[&](auto color){value=color;};press(canvas,point);canvas.cancel_gesture();canvas.color_picked={};
    check(value.has_value(),"display sampling returns a color");return *value;
}
std::shared_ptr<retas::Document> floating(retas::Pixel color=retas::Pixel::rgba8(255,0,0,128)){
    auto data=retas::make_document(32,24);data.layers[0].common.flags[2]=1;data.active_plane()->common.flags[2]=1;
    data.active_plane()->raster->set_pixel(2,2,color);auto owner=std::make_shared<retas::Document>(std::move(data));
    owner->set_region_selection(retas::rectangle_selection({1,1,4,4},{},{32,24}));owner->begin_floating_selection_move("capture");owner->move_floating_selection(4,0);return owner;
}
void floating_views(){
    auto owner=floating();paintman::Canvas canvas(owner),peer(owner);setup(canvas);setup(peer);
    check(canvas.display_cache().pixel(6,2)==qRgba(255,191,191,128)&&!qAlpha(canvas.display_cache().pixel(2,2)),"new Canvas renders the live helper rather than only the cut document");
    check(sample(canvas,{6,2})==retas::Pixel::rgba8(255,191,191,128),"display Spuit reads the same live general helper cache");
    const auto generation=owner->state_generation();canvas.set_color_check(true);
    check(canvas.view_cache().pixel(6,2)==qRgb(127,127,127)&&sample(canvas,{6,2})==retas::Pixel::rgba8(255,191,191,128),"ColorCheck display and pre-check sampling retain separate floating-aware results");
    check(owner->state_generation()==generation&&owner->has_floating_selection(),"ColorCheck and sampling preserve the floating document state");
    const QImage retained=canvas.display_cache(),retained_check=canvas.view_cache();
    const auto rendered=canvas.rendered_pixels;owner->move_floating_selection(2,0);canvas.refresh_damage({1,1,10,4});peer.refresh();
    check(canvas.rendered_pixels-rendered==40&&canvas.display_cache()==peer.display_cache(),"floating damage redraw agrees with a new full shared-view render");
    check(!qAlpha(canvas.display_cache().pixel(6,2))&&canvas.display_cache().pixel(8,2)==qRgba(255,191,191,128),"union damage clears the previous helper position and draws the next position");
    check(retained.pixel(6,2)==qRgba(255,191,191,128)&&retained_check.pixel(6,2)==qRgb(127,127,127),"damage publication preserves external shared QImage snapshots of both caches");
    owner->finalize_floating_selection();canvas.refresh();
    check(!owner->has_floating_selection()&&canvas.display_cache().pixel(8,2)==qRgba(255,127,127,128),"settlement removes the native kind1 second pass and renders stored pixels");
    owner->undo();canvas.refresh();check(owner->has_floating_selection()&&canvas.display_cache().pixel(8,2)==qRgba(255,191,191,128),"Undo restores the helper-aware cache");
    auto replacement=floating(retas::Pixel::rgba8(0,0,255,128));auto prepared=canvas.prepare_document_view(replacement,{16,12});canvas.commit_document_view(std::move(prepared));
    check(canvas.document==replacement&&canvas.display_cache().pixel(6,2)==qRgba(191,191,255,128),"document handoff does not reuse another owner's helper with matching page geometry");
    check(sample(canvas,{6,2})==retas::Pixel::rgba8(191,191,255,128),"handoff publishes the new pre-check sampling cache with the display");
}
void references_and_sampling(){
    auto data=retas::make_document(32,24);data.active_plane()->raster->set_pixel(2,2,retas::Pixel::rgba8(255,0,0,128));
    auto owner=std::make_shared<retas::Document>(std::move(data));paintman::Canvas canvas(owner);setup(canvas);
    auto reference=std::make_shared<retas::Raster>(32,24);retas::fill_rectangle(*reference,{0,0,32,24},retas::Pixel::rgba8(0,0,255,128));
    paintman::LightTableRenderItem item;item.id=1;item.raster=reference;item.see_through=true;int reference_calls{};
    canvas.light_table_render_items=[&]{++reference_calls;return std::vector{item};};
    check(sample(canvas,{2,2})==retas::Pixel::rgba8(192,64,127,192),"Display Spuit composes the independent LightTable set without a second source-alpha attenuation");
    QImage screen(canvas.size(),QImage::Format_ARGB32);screen.fill(Qt::transparent);canvas.render(&screen);
    const auto at=canvas.document_to_viewport().map(QPointF(2,2)).toPoint();
    check(screen.pixel(at)==qRgb(192,64,127),"native cache RGB is displayed directly instead of alpha-blended over white again");
    check(canvas.display_cache().pixel(2,2)==qRgba(255,127,127,128),"per-view references do not modify the document-only sampling cache");
    for(int geometry=0;geometry<3;++geometry){
        item.reference_to_document={};
        if(geometry==0)item.reference_to_document.translate(0.25,0.5);
        if(geometry==1)item.reference_to_document.scale(1.5,1.5);
        if(geometry==2){item.reference_to_document.translate(16,12);item.reference_to_document.rotate(90);item.reference_to_document.translate(-16,-12);}
        const auto picked=sample(canvas,{2,2});screen.fill(Qt::transparent);canvas.render(&screen);
        check(screen.pixel(at)==qRgb(picked.r>>8,picked.g>>8,picked.b>>8),"the existing fractional/scaled/rotated reference adapter agrees between regional sampling and full display");
    }
    item.reference_to_document={};item.unmapped_raster=reference;item.display_mode=paintman::LightTableDisplayMode::Halftone;item.monotone_color=QColor(20,40,60);item.opacity=0.5;item.effective_opacity_percent=50;
    check(sample(canvas,{2,2})==retas::Pixel::rgba8(225,99,116,160),"mapped SeeThrough references retain partial alpha beneath an already translucent Cel");
    item.unmapped_raster.reset();item.display_mode=paintman::LightTableDisplayMode::Color;item.opacity=1;item.effective_opacity_percent=100;
    canvas.set_color_check(true);const auto calls=reference_calls;
    check(sample(canvas,{2,2})==retas::Pixel::rgba8(255,127,127,128)&&reference_calls==calls,"ColorCheck sampling omits LightTable callbacks and returns the pre-check Cel color");
    check(canvas.view_cache().pixel(2,2)==qRgb(127,127,127),"ColorCheck tests complement-cache RGB rather than raw source primary color");
    auto auxiliary=retas::make_document(32,24).layers.front();auxiliary.family=0x10000400;auxiliary.planes[0].raster->set_pixel(2,2,retas::Pixel::rgba8(0,255,0));
    owner->data.layers.push_back(auxiliary);canvas.refresh();
    check(canvas.display_cache().pixel(2,2)==qRgba(0,255,0,255)&&sample(canvas,{2,2})==retas::Pixel::rgba8(255,127,127,128),"filtered ColorCheck sampling excludes auxiliary foreground without changing the ordinary cache");
    canvas.set_color_check(false);bool reentered_color=false;canvas.color_picked=[&](auto){reentered_color=true;};
    canvas.light_table_render_items=[&]{canvas.light_table_render_items={};canvas.refresh();return std::vector<paintman::LightTableRenderItem>{};};
    press(canvas,{2,2});canvas.cancel_gesture();check(!reentered_color,"a reference callback that refreshes the cache invalidates the in-flight display sample");
    QPointer<paintman::Canvas> doomed=new paintman::Canvas(owner);setup(*doomed);bool published=false;
    doomed->color_picked=[&](auto){published=true;};doomed->light_table_render_items=[&]{delete doomed.data();return std::vector<paintman::LightTableRenderItem>{};};
    press(*doomed,{2,2});check(!doomed&&!published,"Display Spuit rejects a reference callback that deletes its Canvas");
}
void admission_and_failure(){
    for(int depth:{1,2,8,16,24}){
        auto data=retas::make_document(32,24,depth);auto& raster=*data.active_plane()->raster;auto bytes=std::make_shared<retas::Bytes>(raster.tile_bytes(),255);
        if(depth==1){raster.color_order=9;data.layers[0].common.resolution=72;raster.resolution=72;}
        raster.tiles[{0,0}]=bytes;auto owner=std::make_shared<retas::Document>(std::move(data));paintman::Canvas canvas(owner);setup(canvas);
        const auto before=canvas.display_cache().copy();canvas.refresh_damage({0,0,2,2});
        check(qAlpha(before.pixel(0,0))==255&&canvas.display_cache()==before,"older readable low-depth and BGR formats retain full/damage display");
    }
    auto data=retas::make_document(32,24);data.unrestored_external_content=true;data.active_plane()->raster->set_pixel(2,2,retas::Pixel::rgba8(12,34,56));
    auto partial=std::make_shared<retas::Document>(std::move(data));paintman::Canvas readable(partial);
    check(readable.display_cache().pixel(2,2)==qRgba(12,34,56,255),"partially restored documents still display their available raster content");
    const auto readable_before=readable.display_cache().copy();partial->data.active_plane()->raster->tiles[{0,0}].reset();bool malformed=false;
    try{readable.refresh();}catch(const std::invalid_argument&){malformed=true;}
    check(malformed&&readable.display_cache()==readable_before,"legacy-readable admission validates storage before a partial-resource fallback can sample it");
    auto owner=floating();paintman::Canvas canvas(owner);const auto before=canvas.display_cache().copy();
    owner->data.active_plane()->raster->tiles[{0,0}].reset();bool invalid=false;
    try{canvas.refresh_damage({0,0,8,8});}catch(const std::invalid_argument&){invalid=true;}
    check(invalid&&canvas.display_cache()==before&&owner->has_floating_selection(),"invalid pending raster cannot publish partial pixels or fall back to a base-only display");
    owner->data.active_plane()->raster->tiles.clear();auto extra=retas::make_document(32,24,24).layers.front();extra.planes[0].raster->color_order=7;owner->data.layers.push_back(extra);bool unsupported=false;
    try{canvas.set_color_check(true);}catch(const retas::UnsupportedPreview&){unsupported=true;}
    check(unsupported&&!canvas.color_check()&&canvas.display_cache()==before&&owner->has_floating_selection(),"unsupported pending combinations preserve both the prior view and the payload on failure");
}
}
int main(int argc,char** argv){QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);QApplication app(argc,argv);app.setOrganizationName("PaintManContractTests");app.setApplicationName("PreviewUi");QStandardPaths::setTestModeEnabled(true);QTemporaryDir temp;if(!temp.isValid())return 1;QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,temp.path());
try{floating_views();references_and_sampling();admission_and_failure();std::cout<<checks<<" preview UI contracts passed\n";return 0;}catch(const std::exception& e){std::cerr<<"after "<<checks<<" checks: "<<e.what()<<'\n';return 1;}}
