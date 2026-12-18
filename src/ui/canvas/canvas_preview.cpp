#include "retas/capacity.hpp"
#include "canvas.hpp"
#include "../preference_settings.hpp"
#include "retas/color_state.hpp"
#include "../panels/light_table.hpp"
#include <algorithm>
#include <cstring>

namespace paintman {
namespace {
retas::Rect native_rect(QRect value){return {value.x(),value.y(),value.width(),value.height()};}
retas::PreviewPixel pixel(QRgb value){return {std::uint8_t(qRed(value)),std::uint8_t(qGreen(value)),std::uint8_t(qBlue(value)),std::uint8_t(qAlpha(value))};}
QRgb packed(retas::PreviewPixel value){return qRgba(value.r,value.g,value.b,value.a);}
QImage image(QSize size){QImage result(size,QImage::Format_ARGB32);if(!size.isEmpty()&&result.isNull())throw std::bad_alloc();return result;}
QImage image(const retas::PreviewImage& source){
    const auto bounds=source.bounds();auto result=image(QSize(bounds.width,bounds.height));
    for(int y=0;y<bounds.height;++y){auto* row=reinterpret_cast<QRgb*>(result.scanLine(y));
        for(int x=0;x<bounds.width;++x)row[x]=packed(source.pixel(bounds.x+x,bounds.y+y));}
    return result;
}
bool excluded(std::uint32_t family){
    switch(family){case 0x10000400:case 0x10010000:case 0x10040000:case 0x18004000:
    case 0x40000800:case 0x40020000:case 0x48040800:return true;default:return false;}
}
void validate_readable(const retas::Raster& raster){
    const bool low=raster.depth==1||raster.depth==2||raster.depth==8||raster.depth==16;
    if(!low&&!raster.can_edit()&&!(raster.depth==24&&raster.color_order==4))throw std::invalid_argument("预览光栅格式无效。");
    if(raster.width<=0||raster.height<=0||raster.width>retas::capacity::extent||raster.height>retas::capacity::extent||std::uint64_t(raster.width)*raster.height>retas::capacity::pixels)
        throw std::invalid_argument("预览光栅尺寸无效。");
    for(const auto& [tile,bytes]:raster.tiles)if(tile.x<0||tile.y<0||std::int64_t(tile.x)*256>=raster.width||std::int64_t(tile.y)*256>=raster.height
        ||!bytes||bytes->size()!=raster.tile_bytes())throw std::invalid_argument("预览光栅图块无效。");
}
void patch(QImage& destination,const QImage& source,QPoint origin) noexcept{
    for(int y=0;y<source.height();++y)std::memcpy(destination.scanLine(origin.y()+y)+origin.x()*4,source.constScanLine(y),std::size_t(source.width())*4);
}
QImage detached_copy(const QImage& source){
    if(source.isNull())throw std::bad_alloc();
    if(source.isDetached())return {};
    auto result=source.copy();if(result.isNull())throw std::bad_alloc();return result;
}
}
Canvas::PreviewCandidate Canvas::prepare_preview(const std::shared_ptr<retas::Document>& owner,QRect region,bool check) const{
    if(const auto session=owner->floating_transform()){
        auto raster=session->preview_raster();
        auto preview=retas::make_document(raster.width,raster.height,raster.depth,raster.resolution);
        preview.active_plane()->raster=std::move(raster);
        return prepare_preview_data(owner,preview,{},region,check);
    }
    return prepare_preview_data(owner,owner->data,owner->floating_selection(),region,check);
}
Canvas::PreviewCandidate Canvas::prepare_preview_data(const std::shared_ptr<retas::Document>& owner,const retas::DocumentData& data,std::shared_ptr<const retas::FloatingSelection> floating,QRect region,bool check,const retas::DrawingPreviewMask* temporary) const{
    const QRect page(0,0,data.base.width(),data.base.height());region=region.intersected(page);
    PreviewCandidate result;result.region=region;
    const bool binary=std::any_of(data.layers.begin(),data.layers.end(),[](const auto& layer){return layer.family==0x11000800;});
    try{
        if(std::uint64_t(page.width())*page.height()>retas::capacity::pixels)throw retas::UnsupportedPreview("大幅画稿使用既有显示路径。");
        result.key=floating;
        if(result.key){
            if(preview_owner_.lock()==owner&&floating_preview_key_&&preview_scene_&&preview_scene_->page_bounds()==native_rect(page)&&preview_dpi_==data.base.dpi
                &&floating_preview_key_->layers==result.key->layers&&floating_preview_key_->kind==result.key->kind
                &&floating_preview_key_->tight_bounds==result.key->tight_bounds)result.helper=floating_preview_;
            if(!result.helper)result.helper=retas::prepare_floating_preview(data,*result.key);
        }
        retas::PreviewOptions display_options;display_options.minimum_line_width=PreferenceSettings().value("PrefInfo/ThickenTooThinLine",0).toBool();
        if(const auto* plane=data.active_plane();plane&&plane->common.opacity_mode==4)display_options.background=retas::Pixel{0,0,0,0};
        else if(transparent_view)display_options.background=retas::color_state_pixel(PreferenceSettings().value("PrefInfo/TransColor",qulonglong(0xffffffffffff0000ull)).toULongLong());
        if(temporary&&!temporary->above_stack){
            display_options.temporary_drawing_owner=temporary->owner_identity;
            display_options.drawing_vector_antialias=temporary->vector_antialias;
        }
        if(temporary&&preview_scene_&&preview_owner_.lock()==owner&&(temporary->above_stack||preview_scene_->has_temporary_drawing(temporary->owner_identity)))
            result.scene=preview_scene_;
        else result.scene.emplace(data,result.key.get(),result.helper,display_options);
        std::array<std::uint64_t,2> costs{};
        auto rendered=result.scene->render_layers(native_rect(region),costs,temporary);result.layers=image(rendered);
        result.scene->finish_background(rendered);result.normal=image(rendered);
        if(check){
            auto options=display_options;options.color_check=true;
            retas::PreviewScene scene(data,result.key.get(),result.helper,options);
            auto checked=scene.render_layers(native_rect(region),costs,temporary);
            scene.finish_background(checked);result.check_source=image(checked);
        }
    }catch(const retas::UnsupportedPreview&){
        // A pending payload must never disappear through a base-only fallback.
        if(floating||temporary)throw;
        for(const auto& layer:data.layers)if(layer.common.flags[1])for(const auto& plane:layer.planes)
            if(plane.common.flags[1]&&plane.raster)validate_readable(*plane.raster);
        result.scene.reset();result.helper.reset();result.key.reset();result.layers={};
        result.normal=image(region.size());
        std::optional<retas::DocumentData> filtered;
        if(check){
            result.check_source=image(region.size());filtered=data;
            for(auto& layer:filtered->layers)if(excluded(layer.family))layer.common.flags[1]=0;
        }
        // Preserve sparse full rendering for the earlier readable-format path.
        std::optional<retas::Raster> full,check_full;
        if(region==page){full=data.composite();if(filtered)check_full=filtered->composite();}
        for(int y=0;y<region.height();++y){
            auto* normal=reinterpret_cast<QRgb*>(result.normal.scanLine(y));
            auto* sampled=check?reinterpret_cast<QRgb*>(result.check_source.scanLine(y)):nullptr;
            for(int x=0;x<region.width();++x){
                const auto p=region.topLeft()+QPoint(x,y);
                const auto c=full?full->pixel(p.x(),p.y()):data.composite_pixel(p.x(),p.y());normal[x]=qRgba(c.r/257,c.g/257,c.b/257,c.a/257);
                if(sampled){const auto c=check_full?check_full->pixel(p.x(),p.y()):filtered->composite_pixel(p.x(),p.y());sampled[x]=qRgba(c.r/257,c.g/257,c.b/257,c.a/257);}
            }
        }
    }
    if(check){
        result.check=image(region.size());
        for(int y=0;y<region.height();++y){auto* destination=reinterpret_cast<QRgb*>(result.check.scanLine(y));
            const auto* source=reinterpret_cast<const QRgb*>(result.check_source.constScanLine(y));
            for(int x=0;x<region.width();++x){const auto c=retas::preview_color_check(pixel(source[x]),paint_check_rgb_,binary);destination[x]=qRgb(c.r>>8,c.g>>8,c.b>>8);}}
    }
    return result;
}
void Canvas::validate_floating_preview(const retas::DocumentData& data,std::shared_ptr<const retas::FloatingSelection> floating) const{
    const QRect page(0,0,data.base.width(),data.base.height());
    auto candidate=prepare_preview_data(document,data,std::move(floating),page,color_check_);
    prepare_preview_write(candidate);
}
void Canvas::prepare_preview_write(PreviewCandidate& candidate) const{
    if(candidate.region.isEmpty()){candidate.write_prepared=true;return;}
    candidate.write_normal=detached_copy(cached_);candidate.write_layers=candidate.scene?detached_copy(preview_layers_):QImage{};
    candidate.write_check_source=!candidate.check.isNull()?detached_copy(color_check_source_cached_):QImage{};
    candidate.write_check=!candidate.check.isNull()?detached_copy(color_check_cached_):QImage{};
    candidate.write_prepared=true;
}
void Canvas::publish_preview(PreviewCandidate&& candidate,bool full){
    if(full){cached_.swap(candidate.normal);preview_layers_.swap(candidate.layers);color_check_source_cached_.swap(candidate.check_source);color_check_cached_.swap(candidate.check);}
    else{
        // Complete any COW allocation before publishing the first changed pixel.
        if(!candidate.write_prepared)prepare_preview_write(candidate);
        if(!candidate.write_normal.isNull())cached_.swap(candidate.write_normal);if(!candidate.write_layers.isNull())preview_layers_.swap(candidate.write_layers);
        if(!candidate.write_check_source.isNull())color_check_source_cached_.swap(candidate.write_check_source);if(!candidate.write_check.isNull())color_check_cached_.swap(candidate.write_check);
        patch(cached_,candidate.normal,candidate.region.topLeft());
        if(candidate.scene)patch(preview_layers_,candidate.layers,candidate.region.topLeft());
        if(!candidate.check.isNull()){patch(color_check_source_cached_,candidate.check_source,candidate.region.topLeft());patch(color_check_cached_,candidate.check,candidate.region.topLeft());}
    }
    preview_scene_=std::move(candidate.scene);floating_preview_=std::move(candidate.helper);floating_preview_key_=std::move(candidate.key);
    if(preview_scene_)preview_scene_->publish_vector_cache_extents(document->data);
    preview_owner_=document;preview_dpi_=document->data.base.dpi;++preview_serial_;
}
retas::LightTableScene Canvas::prepare_light_table_scene(const std::vector<LightTableRenderItem>& items) const{
    std::vector<retas::LightTableRow> rows;rows.reserve(items.size());
    for(const auto& item:items){
        const auto source=item.unmapped_raster?item.unmapped_raster:item.raster;
        if(!source)continue;
        const auto& m=item.reference_to_document;
        if(!m.isAffine())throw std::invalid_argument("灯箱变换无效。");
        retas::LightTableRow row;row.id=item.id;row.source=source;
        row.source_to_document={m.m11(),m.m12(),m.m21(),m.m22(),m.dx(),m.dy()};
        row.options.effective_opacity_percent=item.effective_opacity_percent;
        row.options.see_through=item.see_through;row.options.color_mapping_applied=!item.unmapped_raster;
        row.options.mode=item.display_mode==LightTableDisplayMode::Monotone?retas::PreviewReferenceMode::Monotone:item.display_mode==LightTableDisplayMode::Halftone?retas::PreviewReferenceMode::Halftone:retas::PreviewReferenceMode::Color;
        row.options.monotone_color=retas::Pixel::rgba8(item.monotone_color.red(),item.monotone_color.green(),item.monotone_color.blue());
        rows.push_back(std::move(row));
    }
    return retas::LightTableScene(rows,light_table_scene_?&*light_table_scene_:nullptr);
}
retas::PreviewImage Canvas::prepare_light_table(QRect region,const std::vector<LightTableRenderItem>& items){
    auto candidate=prepare_light_table_scene(items);
    auto result=candidate.render(native_rect(region));light_table_scene_=std::move(candidate);return result;
}
std::vector<std::pair<QPoint,QImage>> Canvas::light_table_images(QRect region,const std::vector<LightTableRenderItem>& items){
    auto candidate=prepare_light_table_scene(items);const auto tiles=candidate.render_sparse(native_rect(region));
    std::vector<std::pair<QPoint,QImage>> result;result.reserve(tiles.size());
    for(const auto& tile:tiles){auto converted=image(tile);
        for(int y=0;y<converted.height();++y){auto* row=reinterpret_cast<QRgb*>(converted.scanLine(y));
            for(int x=0;x<converted.width();++x)row[x]|=0xff000000u;}
        result.emplace_back(QPoint(tile.bounds().x,tile.bounds().y),std::move(converted));}
    light_table_scene_=std::move(candidate);return result;
}
QImage Canvas::light_table_image(QRect region,const std::vector<LightTableRenderItem>& items,bool display){
    const auto references=prepare_light_table(region,items);auto result=image(references);
    // This older display path paints the set over the white page, before CEL.
    for(int y=0;y<result.height();++y){auto* row=reinterpret_cast<QRgb*>(result.scanLine(y));
        for(int x=0;x<result.width();++x)row[x]=display?(row[x]|0xff000000u):packed(retas::light_table_straight(references.pixel(region.x()+x,region.y()+y)));}
    return result;
}
QImage Canvas::compose_native_preview(QRect region,const std::vector<LightTableRenderItem>& items,bool display){
    region=region.intersected(cached_.rect());if(region.isEmpty())return {};
    if(items.empty()){
        light_table_scene_.reset();auto result=cached_.copy(region);if(result.isNull())throw std::bad_alloc();
        if(display)for(int y=0;y<result.height();++y){auto* row=reinterpret_cast<QRgb*>(result.scanLine(y));for(int x=0;x<result.width();++x)row[x]|=0xff000000u;}
        return result;
    }
    retas::PreviewImage content(native_rect(region));const auto references=prepare_light_table(region,items);
    for(int y=region.top();y<=region.bottom();++y)for(int x=region.left();x<=region.right();++x)content.set_pixel(x,y,pixel(preview_layers_.pixel(x,y)));
    for(int y=region.top();y<=region.bottom();++y)for(int x=region.left();x<=region.right();++x)content.set_pixel(x,y,retas::preview_cache_behind(content.pixel(x,y),references.pixel(x,y)));
    preview_scene_->finish_background(content);auto result=image(content);
    if(display)for(int y=0;y<result.height();++y){auto* row=reinterpret_cast<QRgb*>(result.scanLine(y));for(int x=0;x<result.width();++x)row[x]=qRgb(qRed(row[x]),qGreen(row[x]),qBlue(row[x]));}
    return result;
}
std::shared_ptr<const retas::Raster> Canvas::motion_light_table(){
    if(!document||!light_table_render_items)return {};const auto items=light_table_render_items();if(items.empty())return {};
    const auto image=light_table_image({0,0,document->data.base.width(),document->data.base.height()},items,false);
    return std::make_shared<retas::Raster>(import_image(image,document->data.base.dpi));
}

}
