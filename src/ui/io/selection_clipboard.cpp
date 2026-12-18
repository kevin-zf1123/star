#include "retas/capacity.hpp"
#include "selection_clipboard.hpp"
#include "retas/clipboard.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/raster_stroke_pixels.hpp"
#include "retas/resolution_raster.hpp"
#include "text_render.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace paintman {
NativeSelectionClipboard& native_selection_clipboard(){static NativeSelectionClipboard holder;return holder;}
std::shared_ptr<const retas::SelectionCopyPacket> prepare_native_paste(std::shared_ptr<const retas::SelectionCopyPacket> packet,const retas::DocumentData& target){
    if(!packet||!packet->layers||std::ranges::none_of(*packet->layers,[](const auto& owner){return owner.family==0x40000800u||owner.family==0x48040800u;}))return packet;
    const auto imported=retas::prepare_plain_paste(target,*packet);auto prepared=std::make_shared<retas::SelectionCopyPacket>(*packet);
    retas::DocumentData fonts;fonts.base=target.base;fonts.layers=*imported.floating->layers;retas::TextFontBackend backend;backend.prepare_image(fonts);
    prepared->layers=std::make_shared<const std::vector<retas::Layer>>(std::move(fonts.layers));prepared->tight_bounds=imported.floating->tight_bounds;prepared->capture_frame=imported.floating->capture_frame;return prepared;
}
SelectionClipboardMimeData::SelectionClipboardMimeData(const SelectionClipboardExport& exported,std::weak_ptr<retas::Document> source)
    :payload(exported.payload),source_document(std::move(source)){
    if(!exported.image.isNull())setImageData(exported.image);
}
namespace {
struct Frame {std::int64_t left{},top{},right{},bottom{};};
bool supported_frame(Frame frame) noexcept{
    const auto width=frame.right-frame.left,height=frame.bottom-frame.top;
    return frame.left>=std::numeric_limits<int>::min()&&frame.top>=std::numeric_limits<int>::min()
        &&frame.right<=std::numeric_limits<int>::max()&&frame.bottom<=std::numeric_limits<int>::max()
        &&width>0&&height>0&&width<=retas::capacity::extent&&height<=retas::capacity::extent&&width*height<=retas::capacity::pixels;
}
Frame frame_at(retas::Rect bounds,std::int64_t x,std::int64_t y) noexcept{
    const auto left=std::int64_t(bounds.x)+x,top=std::int64_t(bounds.y)+y;
    return {left,top,left+bounds.width,top+bounds.height};
}
bool supported_plane(const retas::Layer& layer,const retas::Plane& plane,double dpi) noexcept{
    const bool line=layer.family==0x22100000||layer.family==0x24400000,paint=layer.family==0x21200000||layer.family==0x20800000,extension=layer.family==0x40002000||layer.family==0x40004000;
    if(line||paint||extension){
        if(layer.opaque||plane.opaque||plane.raster||!std::isfinite(dpi)||dpi<=0||layer.common.resolution!=dpi
            ||(layer.common.depth!=32&&layer.common.depth!=64)||layer.planes.empty())return false;
        return std::ranges::all_of(layer.planes,[&](const auto& p){return !p.opaque&&!p.raster&&p.common.resolution==dpi*16&&p.common.opacity_mode==1
            &&(extension?(p.family==(layer.family==0x40002000?0x40000002u:0x40000001u)):line?(p.family==0x21210001||p.family==0x21220001||p.family==0x21110001||p.family==0x21120001):(p.family==0x22100001||p.family==0x22100002||p.family==0x21110001||p.family==0x21120001));});
    }
    if(layer.opaque||plane.opaque||(layer.family&0xf0000000u)!=0x10000000u
        ||(plane.family&0xf0000000u)!=0x10000000u||!plane.raster||!retas::raster_stroke_surface_supported(*plane.raster)
        ||!std::isfinite(dpi)||dpi<=0||layer.common.resolution!=dpi||!std::isfinite(plane.common.resolution)||plane.common.resolution<=0)return false;
    const auto& raster=*plane.raster;
    if(raster.resolution!=plane.common.resolution||raster.width<=0||raster.height<=0||raster.width>retas::capacity::extent||raster.height>retas::capacity::extent
        ||std::uint64_t(raster.width)*raster.height>retas::capacity::pixels)return false;
    const auto tile_bytes=raster.tile_bytes();
    for(const auto& [tile,bytes]:raster.tiles)
        if(tile.x<0||tile.y<0||std::int64_t(tile.x)*256>=raster.width||std::int64_t(tile.y)*256>=raster.height
            ||!bytes||bytes->size()!=tile_bytes)return false;
    return true;
}
int coordinate(std::int64_t value){
    if(value<std::numeric_limits<int>::min()||value>std::numeric_limits<int>::max())
        throw std::invalid_argument("剪贴板图像坐标超出支持范围。");
    return int(value);
}
void validate_frame(retas::Rect frame){
    if(frame.width<=0||frame.height<=0||frame.width>retas::capacity::extent||frame.height>retas::capacity::extent
        ||std::uint64_t(frame.width)*frame.height>retas::capacity::pixels)
        throw std::invalid_argument("剪贴板图像尺寸超出支持范围。");
    coordinate(std::int64_t(frame.x)+frame.width);coordinate(std::int64_t(frame.y)+frame.height);
}
std::optional<retas::Rect> selected_frame(const retas::DocumentData& data){
    // Without a selection, COPY derives the capture frame from source
    // geometry, including selected artwork outside the document page.
    std::int64_t left{},top{},right{},bottom{};bool found=false;
    for(const auto& layer:data.layers){
        if(!layer.common.flags[1]||!layer.common.flags[2]
            ||layer.family==0x40000200||layer.family==0x40001000)continue;
        if(layer.common.width<=0||layer.common.height<=0)
            throw std::invalid_argument("剪贴板源图层尺寸无效。");
        const auto x=std::int64_t(layer.common.x),y=std::int64_t(layer.common.y);
        const auto r=x+layer.common.width,b=y+layer.common.height;
        if(!found){left=x;top=y;right=r;bottom=b;found=true;}
        else{left=std::min(left,x);top=std::min(top,y);right=std::max(right,r);bottom=std::max(bottom,b);}
    }
    if(!found)return {};
    return retas::Rect{coordinate(left),coordinate(top),coordinate(right-left),coordinate(bottom-top)};
}
QImage export_image(const retas::DocumentData& source,const retas::FloatingSelection& payload,retas::Rect frame){
    auto render=retas::make_document(frame.width,frame.height,32,source.base.dpi);
    render.layers=*payload.layers;
    std::uint64_t converted_bytes{},conversion_work{};
    for(auto& layer:render.layers){
        layer.common.x=coordinate(std::int64_t(layer.common.x)+payload.delta[0]-frame.x);
        layer.common.y=coordinate(std::int64_t(layer.common.y)+payload.delta[1]-frame.y);
        for(auto& plane:layer.planes){if(!plane.raster)continue;const auto& raster=*plane.raster;
            if(raster.depth>=32&&plane.common.resolution==source.base.dpi)continue;
            const auto w=std::trunc(raster.width*source.base.dpi/plane.common.resolution),h=std::trunc(raster.height*source.base.dpi/plane.common.resolution);
            if(!std::isfinite(w)||!std::isfinite(h)||w<1||h<1||w>retas::capacity::extent||h>retas::capacity::extent)throw std::invalid_argument("剪贴板外部图像转换超出支持范围。");
            const auto area=std::uint64_t(w)*std::uint64_t(h),storage=std::uint64_t((int(w)+255)/256)*((int(h)+255)/256)*256*256*4;
            const auto visits=plane.common.resolution==source.base.dpi?area:raster.width==int(w)&&raster.height==int(h)?raster.tiles.size()*65536+area:
                std::uint64_t(raster.width+int(w))*(raster.height+int(h))+2*area;
            if(storage>retas::capacity::bytes-converted_bytes||visits>retas::capacity::counter-conversion_work)throw std::length_error("剪贴板外部图像转换的累计资源超出支持范围。");
            converted_bytes+=storage;conversion_work+=visits;
            const auto mapped=plane.common.resolution==source.base.dpi?raster:retas::resolution_raster(raster,{0,0,raster.width,raster.height},int(w),int(h),source.base.dpi);
            retas::Raster rgba(int(w),int(h),32,source.base.dpi);
            for(const auto& [tile,bytes]:mapped.tiles)for(int y=tile.y*256;y<std::min((tile.y+1)*256,mapped.height);++y)for(int x=tile.x*256;x<std::min((tile.x+1)*256,mapped.width);++x){const auto p=retas::raster_stroke_surface_pixel(mapped,x,y);if(p.a)rgba.set_pixel(x,y,p);}
            plane.raster=std::move(rgba);plane.common.resolution=source.base.dpi;plane.common.width=int(w);plane.common.height=int(h);plane.common.depth=32;
        }
    }
    // This is the external RGBA image adapter, not the native floating
    // preview cache. Internal plane bytes remain intact in payload.
    const auto raster=render.composite();
    QImage image(frame.width,frame.height,QImage::Format_ARGB32);
    if(image.isNull())throw std::bad_alloc();
    image.fill(Qt::transparent);
    for(const auto& [tile,bytes]:raster.tiles){
        const int left=tile.x*256,top=tile.y*256;
        for(int y=top;y<std::min(top+256,raster.height);++y){
            auto row=reinterpret_cast<QRgb*>(image.scanLine(y));
            for(int x=left;x<std::min(left+256,raster.width);++x){
                const auto p=raster.pixel(x,y);row[x]=qRgba(p.r/257,p.g/257,p.b/257,p.a/257);
            }
        }
    }
    return image;
}
}
bool can_copy_selection(const retas::Document& document) noexcept{
    const auto& data=document.data;
    if(document.has_floating_selection()){
        const auto& live=*document.floating_selection();
        if(!live.active()||live.target||!live.layers||live.layers->empty())return false;
        const auto bounds=live.capture_frame.width>0&&live.capture_frame.height>0?live.capture_frame:live.tight_bounds;
        if(!supported_frame(frame_at(bounds,live.delta[0],live.delta[1])))return false;
        if(!live.same_document_source){
            if((live.kind!=retas::FloatingKind::General&&live.kind!=retas::FloatingKind::PaintMono)||live.sources||live.capture_frame.width<=0||live.capture_frame.height<=0)return false;
            const auto valid_geometry=[](retas::Rect bounds,std::int64_t dx,std::int64_t dy,bool allow_empty){
                if(bounds.width<0||bounds.height<0||(!allow_empty&&(!bounds.width||!bounds.height)))return false;
                if(bounds.width&&bounds.height&&(bounds.width>retas::capacity::extent||bounds.height>retas::capacity::extent
                    ||std::uint64_t(bounds.width)*bounds.height>retas::capacity::pixels))return false;
                const auto frame=frame_at(bounds,dx,dy);
                return frame.left>=std::numeric_limits<int>::min()&&frame.top>=std::numeric_limits<int>::min()
                    &&frame.right<=std::numeric_limits<int>::max()&&frame.bottom<=std::numeric_limits<int>::max();
            };
            if(!valid_geometry(live.capture_frame,0,0,false)||!valid_geometry(live.tight_bounds,0,0,true)
                ||!valid_geometry(live.tight_bounds,live.delta[0],live.delta[1],true))return false;
            std::uint64_t tile_bytes{};
            for(const auto& layer:*live.layers){
                if(layer.family==0x22100000||layer.family==0x24400000||layer.family==0x21200000||layer.family==0x20800000||layer.family==0x40002000||layer.family==0x40004000){
                    if(layer.planes.empty()||!valid_geometry({layer.common.x,layer.common.y,layer.common.width,layer.common.height},live.delta[0],live.delta[1],false))return false;
                    for(const auto& p:layer.planes)if(!supported_plane(layer,p,data.base.dpi))return false;continue;
                }
                if((layer.family&0xf0000000u)!=0x10000000u||layer.planes.empty()
                    ||!valid_geometry({layer.common.x,layer.common.y,layer.common.width,layer.common.height},0,0,false)
                    ||!valid_geometry({layer.common.x,layer.common.y,layer.common.width,layer.common.height},live.delta[0],live.delta[1],false))return false;
                for(const auto& plane:layer.planes){
                    if((plane.family&0xf0000000u)!=0x10000000u||!supported_plane(layer,plane,data.base.dpi)
                        ||std::uint64_t(plane.raster->width)*plane.raster->height>retas::capacity::pixels)return false;
                    const auto size=plane.raster->tile_bytes();
                    if(plane.raster->tiles.size()>(retas::capacity::bytes-tile_bytes)/size)return false;
                    tile_bytes+=size*plane.raster->tiles.size();
                }
            }
            return true;
        }
        if(!live.sources||live.layers->size()!=live.sources->size())return false;
        for(std::size_t i=0;i<live.layers->size();++i){
            const auto& source=(*live.layers)[i];const auto& mapping=(*live.sources)[i];
            if(mapping.layer>=data.layers.size()||source.family!=data.layers[mapping.layer].family
                ||source.planes.size()!=mapping.planes.size())return false;
            const auto& owner=data.layers[mapping.layer];
            for(std::size_t p=0;p<source.planes.size();++p){
                const auto target=mapping.planes[p];
                if(target>=owner.planes.size()||source.planes[p].family!=owner.planes[target].family
                    ||!supported_plane(source,source.planes[p],data.base.dpi)||!supported_plane(owner,owner.planes[target],data.base.dpi))return false;
            }
        }
        return true;
    }
    const auto& selection=document.region_selection;Frame frame{};bool have_frame=false;
    if(selection.active()){
        frame=frame_at(selection.bounds,selection.origin[0],selection.origin[1]);have_frame=true;
    }else{
        for(const auto& layer:data.layers){
            if(!layer.common.flags[1]||!layer.common.flags[2]||layer.family==0x40000200||layer.family==0x40001000)continue;
            if(layer.common.width<=0||layer.common.height<=0)return false;
            const Frame next{layer.common.x,layer.common.y,std::int64_t(layer.common.x)+layer.common.width,std::int64_t(layer.common.y)+layer.common.height};
            if(!have_frame){frame=next;have_frame=true;}
            else{frame={std::min(frame.left,next.left),std::min(frame.top,next.top),std::max(frame.right,next.right),std::max(frame.bottom,next.bottom)};}
        }
    }
    if(!have_frame||!supported_frame(frame))return false;
    const bool one_layer=std::count_if(data.layers.begin(),data.layers.end(),[](const auto& layer){return layer.common.flags[2]!=0;})==1;
    bool eligible=false;
    for(const auto& layer:data.layers){
        if(!layer.common.flags[1]||!layer.common.flags[2]||layer.family==0x40000200||layer.family==0x40001000)continue;
        if(!(layer.family&0x20000000u)&&(frame.left>=std::int64_t(layer.common.x)+std::max(0,layer.common.width)
            ||frame.top>=std::int64_t(layer.common.y)+std::max(0,layer.common.height)
            ||frame.right<=layer.common.x||frame.bottom<=layer.common.y))continue;
        for(const auto& plane:layer.planes){
            if(!plane.common.flags[1]||(one_layer&&!plane.common.flags[2]))continue;
            if(!supported_plane(layer,plane,data.base.dpi))return false;
            eligible=true;
        }
    }
    return eligible;
}
std::optional<SelectionClipboardExport> prepare_selection_clipboard(const retas::Document& document){
    SelectionClipboardExport result;
    if(document.has_floating_selection()){
        result.payload=document.floating_selection();
        if(result.payload->same_document_source)retas::validate_local_floating(document.data,*result.payload);
        else retas::validate_foreign_floating(document.data,*result.payload);
    }else{
        auto selection=document.region_selection;
        if(!selection.active()){
            const auto frame=selected_frame(document.data);if(!frame)return {};
            validate_frame(*frame);
            selection=retas::full_selection(frame->width,frame->height,{frame->x,frame->y});
        }
        if(document.application_vector_selection_flags)selection.vector_flags=*document.application_vector_selection_flags;
        validate_frame(selection.document_bounds());
        auto capture=retas::prepare_floating_capture(document.data,selection);
        if(!capture.floating)return {};
        result.payload=std::move(capture.floating);result.cut_remainder=std::move(capture.remainder);
    }
    auto frame=result.payload->capture_frame;
    // Floating history intentionally omits the original capture frame.
    if(frame.width<=0||frame.height<=0)frame=result.payload->tight_bounds;
    frame.x=coordinate(std::int64_t(frame.x)+result.payload->delta[0]);
    frame.y=coordinate(std::int64_t(frame.y)+result.payload->delta[1]);
    validate_frame(frame);result.image_bounds=frame;
    result.image=export_image(document.data,*result.payload,frame);
    return result;
}
SelectionClipboardExport prepare_selection_clipboard(const retas::DocumentData& source,const retas::SelectionCopyPacket& packet){
    SelectionClipboardExport result;if(!packet.layers||packet.layers->empty())return result;
    auto payload=std::make_shared<retas::FloatingSelection>();payload->kind=retas::FloatingKind::General;payload->layers=packet.layers;payload->capture_frame=packet.capture_frame;payload->tight_bounds=packet.tight_bounds;result.payload=std::move(payload);
    //System RGBA is an adapter. Native typed content remains available when
    //the system image renderer cannot represent its owner family.
    if(packet.capture_frame.width>0&&packet.capture_frame.height>0&&std::ranges::all_of(*packet.layers,[](const auto& l){return std::ranges::all_of(l.planes,[](const auto& p){return p.raster.has_value();});})){
        validate_frame(packet.capture_frame);result.image_bounds=packet.capture_frame;result.image=export_image(source,*result.payload,packet.capture_frame);
    }return result;
}
}
