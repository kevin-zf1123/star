#include "transform_art.hpp"
#include "../drawing_planes.hpp"
#include "../../document/selection/selection_raster.hpp"
#include "retas/brush/engine.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace retas::studio {
namespace {
using Point = ContinuousViewPoint;
void poll(std::stop_token stop) {
    if (stop.stop_requested()) throw std::runtime_error("transform.cancelled");
}
Rect clipped_bounds(std::span<const Point> corners, const Homography& transform, int width, int height) {
    double l=width,t=height,r=0,b=0;
    for (auto corner : corners) {
        auto p=transform.map(corner);
        l=std::min(l,p.x);r=std::max(r,p.x);t=std::min(t,p.y);b=std::max(b,p.y);
    }
    if (!(l<r && t<b)) return {};
    const auto x=int(std::max(0.,std::floor(l))),y=int(std::max(0.,std::floor(t)));
    return {x,y,int(std::min(double(width),std::ceil(r)))-x,int(std::min(double(height),std::ceil(b)))-y};
}
bool selected(const RegionSelection& sel, const Rect& bounds, Point p) {
    if (p.x < bounds.x || p.y < bounds.y || p.x >= double(bounds.x)+bounds.width ||
        p.y >= double(bounds.y)+bounds.height || p.x < INT_MIN || p.y < INT_MIN ||
        p.x >= double(INT_MAX)+1 || p.y >= double(INT_MAX)+1) return false;
    return sel.contains_document(int(std::floor(p.x)),int(std::floor(p.y)));
}
RegionSelection transform_mask(const DocumentData& d,const RegionSelection& before,const Homography& h,
                               const Homography& inverse, std::span<const Point> outline,std::stop_token stop) {
    const auto w=d.base.width(),height=d.base.height();
    const auto b=clipped_bounds(outline,h,w,height);
    if (b.width<=0 || b.height<=0) throw std::invalid_argument("transform.outside");
    const auto source=before.document_bounds();
    auto result=std::make_shared<BinaryMask>(w,height);
    for(int y=b.y;y<b.y+b.height;++y) {
        poll(stop);
        for(int x=b.x;x<b.x+b.width;++x) {
            auto p=inverse.project({x+.5,y+.5});
            if (p && selected(before,source,*p)) result->set(x,y);
        }
    }
    auto extent=result->extent(b);
    if (extent.width<=0 || extent.height<=0) throw std::invalid_argument("transform.outside");
    RegionSelection next{SelectionLayerState::Mask,extent,{},std::move(result),{w,height}};
    next.carrier_dpi=d.base.dpi;
    next.vector_flags=before.vector_flags;
    return next;
}
// Transform the binary, 32- or 64-bit samples from the frozen source once.
// Nearest-neighbor lookup preserves trace colors and packed bit boundaries.
bool transform_pixels(const Layer& owner, Plane& plane, const RegionSelection& sel, const Homography& h,
                      std::span<const Point> hull, std::stop_token stop) {
    const auto source=*plane.raster;
    const auto pitch=std::max(1u,line_bitmap_scale(owner,plane));
    const auto from_document=Homography::scale(pitch,pitch) *
                             Homography::translate(-double(owner.common.x),-double(owner.common.y));
    const auto to_document=from_document.inverse();
    const auto to_source=h.inverse()*to_document;
    const auto region=sel.document_bounds();
    const auto target=clipped_bounds(hull,from_document*h,source.width,source.height);
    if (target.width<=0 || target.height<=0) throw std::invalid_argument("transform.outside");
    auto& out=*plane.raster;
    // Sparse source clearing visits only allocated blocks. The source remains
    // immutable even when target and source rectangles overlap.
    for(const auto& [tile,block]:source.tiles) {
        poll(stop);
        auto x0=tile.x*Raster::tile_side,y0=tile.y*Raster::tile_side;
        auto x1=std::min(source.width,x0+Raster::tile_side),y1=std::min(source.height,y0+Raster::tile_side);
        for(int y=y0;y<y1;++y) {
            const auto line=std::int64_t(owner.common.y)+y/int(pitch);
            if(line<region.y || line>=std::int64_t(region.y)+region.height) continue;
            for(int x=x0;x<x1;++x) {
                if (!selected(sel,region,to_document.map({x+.5,y+.5}))) continue;
                const auto raw=selection_detail::raw_pixel(source,x,y);
                if (raw!=selection_detail::clear_word(source.depth))
                    selection_detail::store_raw_pixel(out,x,y,selection_detail::clear_word(source.depth));
            }
        }
    }
    const auto source_grid=from_document*to_source;
    const int right=target.x+target.width;
    for (int y=target.y;y<target.y+target.height;++y) {
        poll(stop);
        for(int x=target.x;x<right;++x) {
            const Point at{x+.5,y+.5};
            const auto p=to_source.project(at);
            if(!p || !selected(sel,region,*p)) continue;
            auto q=source_grid.project(at);
            if(!q||q->x<0||q->y<0||q->x>=source.width||q->y>=source.height)continue;
            const int sx=int(q->x),sy=int(q->y);
            if (source.depth==1) {
                if (selection_detail::raw_pixel(source,sx,sy))
                    selection_detail::store_raw_pixel(out,x,y,1);
                continue;
            }
            auto pixel=source.pixel(sx,sy);
            if (!pixel.a || (plane.common.opacity_mode==5 && pixel.r==65535 && pixel.g==65535 && pixel.b==65535))
                continue;
            if (pixel.a!=65535) pixel=over(out.pixel(x,y),pixel,65535);
            out.set_pixel(x,y,pixel);
        }
    }
    out.optimize_storage();
    if(out.same_pixels(source)) return false;
    plane.pixels_changed=plane.raster_modified=true;
    // Raster operations establish a new pixel base, as do bucket and paste.
    // The unmodified stroke attachment remains part of the undo snapshot.
    plane.ink.reset();
    return true;
}
} // namespace
std::vector<std::size_t> transform_planes(const DocumentData& d) {
    const auto* current = d.active_plane();
    if (!current || d.unrestored_external_content) throw std::invalid_argument("transform.unsupported");
    const auto& layer=d.layers.at(d.current_layer);
    if(layer.opaque || layer.common.flags[0] || !layer.common.flags[1] || current->opaque ||
       current->common.flags[0] || !current->common.flags[1])
        throw std::invalid_argument("transform.locked");
    if (layer.common.resolution!=d.base.dpi) throw std::invalid_argument("transform.unsupported");
    std::vector<std::size_t> result;
    for (std::size_t j=0;j<layer.planes.size();++j) {
        auto& p=layer.planes[j];
        if (&p!=current && (!current->common.flags[2] || !p.common.flags[2])) continue;
        if(p.opaque || p.common.flags[0] || !p.common.flags[1])continue;
        const bool vector=d.dga && (layer.family==0x22100000 || layer.family==0x24400000) &&
                         (p.family==0x21210001 || p.family==0x21220001);
        const bool raster=p.raster && p.raster->can_edit() && p.raster->resolution==d.base.dpi;
        if (!vector && !raster && !line_bitmap_scale(layer,p)) throw std::invalid_argument("transform.unsupported");
        result.push_back(j);
    }
    return result;
}
TransformedArt transform_art(DocumentData data,const RegionSelection& area,const Homography& h,std::stop_token stop) {
    poll(stop);
    ArtTargets targets{{std::size_t(data.current_layer),transform_planes(data)}};
    return transform_checked_art(std::move(data),area,area,h,targets,false,stop);
}
TransformedArt transform_checked_art(DocumentData data,const RegionSelection& area,const RegionSelection& live,
                                     const Homography& h,const ArtTargets& targets,bool keep,std::stop_token stop) {
    poll(stop);
    if(targets.empty())throw std::invalid_argument("transform.locked");
    const auto outline=TransformBox::outline(area);
    if(outline.empty())throw std::invalid_argument("selection.first");
    if(h==Homography{})return {std::move(data),live,false};
    auto selected_area=keep?live:transform_mask(data,area,h,h.inverse(),outline,stop);
    selected_area.vector_flags=live.vector_flags;
    bool changed=false;
    auto initial=data.current_layer;
    for(const auto& [i,planes]:targets) {
        poll(stop);
        data.current_layer=int(i);
        auto& owner=data.layers.at(i);
        if(owner.opaque || owner.common.flags[0] || !owner.common.flags[1] ||
           !owner.appearance.visible() || owner.appearance.lock_alpha)throw std::invalid_argument("transform.locked");
        std::vector<std::size_t> vectors;
        for(auto j:planes) {
            auto& p=owner.planes.at(j);
            if(p.opaque || p.common.flags[0] || !p.common.flags[1])throw std::invalid_argument("transform.locked");
            if(!p.raster)vectors.push_back(j);
            else changed|=transform_pixels(owner,p,area,h,outline,stop);
        }
        if(!vectors.empty())changed|=transform_lines(data,vectors,area,h,stop);
    }
    data.current_layer=initial;
    poll(stop);
    return {std::move(data),std::move(selected_area),changed};
}
void publish_transform(Document& doc,TransformedArt&& update,const std::string& label){
    if (doc.has_floating_selection() || doc.has_floating_transform() || doc.has_frame_move() ||
        doc.has_text_preview() || doc.has_vanishing_point_move())
        throw std::invalid_argument("transform.stale");
    if (!update.changed) {
        if (update.selection.mask!=doc.region_selection.mask)
            doc.select_region(std::move(update.selection),label);
        return;
    }
    auto before=std::move(doc.data);
    doc.data=std::move(update.data);
    try {
        doc.commit_raster_selection(std::move(before),doc.region_selection,std::move(update.selection),label);
    } catch (...) {
        doc.data=std::move(before);
        throw;
    }
}
} // namespace retas::studio
